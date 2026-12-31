"""Recode the authenticated Medium checkpoint. No corpus or evaluation input."""
from pathlib import Path
import hashlib, struct, subprocess, sys
import numpy as np

src, dest, *limits = sys.argv[1:]
limits = [int(float(x)*1e6) for x in limits]
assert len(limits)==6  # vocabulary, c2,c3,c4,w2,w3 (millions)
data = np.memmap(src, 'u1', 'r')
assert hashlib.sha256(data).hexdigest() == '37728d390bd61eca502e86cd998e23822e7aeae16911f90045e6d26102622b13'
sections = data[40:232].view('u8').reshape(-1,2)
def read(i, width=1):
    off,n = map(int,sections[i])
    if i in (0,2): return data[off:off+n]
    return data[off:off+4*n*width].view('u4').reshape(n,width)

def top(cost, n):
    if n>=len(cost): return np.isfinite(cost)
    idx=np.argpartition(cost,n-1)[:n]
    result=np.zeros(len(cost),bool)
    result[idx]=True
    return result & np.isfinite(cost)

def offsets(count):
    return np.r_[0,np.cumsum(count,dtype='u4')].astype('u4')

def filtered_pool(pool,starts,keep):
    return pool[np.repeat(keep,np.diff(starts).astype(int))]

w=read(1,6).copy()
w[-1,0]=len(read(0))
f=w.view('f')
cost=-np.maximum(f[:,2],f[:,4]-1)
cost[(w[:,5]&255)==1]=-1
cost[:4]=cost[-1]=-1
keep=top(cost,limits[0])
np.save(Path(dest).with_suffix(".mask.npy"),keep[:-1])
ids=np.cumsum(keep,dtype='u4')-1
text=filtered_pool(read(0),w[:,0],keep[:-1])
t=read(3,3)
kt=keep[t[:,0]]
codes=filtered_pool(read(2),np.r_[t[:,1],len(read(2))],kt)
terms=t[kt].copy()
terms[:,0]=ids[terms[:,0]]
mapping=offsets(kt)
ranges=mapping[read(4).ravel()]
a=read(5,2)
abbr=a[kt[a[:,1]]].copy()
abbr[:,1]=mapping[abbr[:,1]]
out=open(dest,'wb')
out.write(b'HQ01'+data[24:40].tobytes())
def frame(x):
    blob=subprocess.check_output(['zstd','-5','-q','-c','-T1'],input=x.tobytes())
    out.write(struct.pack('<I',len(blob)))
    out.write(blob)

def quant(x):
    # 256 reconstruction levels over this order's measured range.
    lo,hi=x.min(),x.max()
    step=np.float32((hi-lo)/255) if hi>lo else np.float32(1)
    out.write(struct.pack('<ff',lo,step))
    frame(np.rint((x-lo)/step).clip(0,255).astype('u1'))

def integer(x,width):
    for i in range(width): frame((x>>(8*i)).astype('u1'))

def count(n): out.write(struct.pack('<I',n))
for pool in (text,codes):
    count(len(pool)); frame(pool)
count(len(terms))
integer(terms[:,0],3)
frame(terms[:,2])
frame(ranges)
count(len(abbr))
integer(np.diff(abbr[:,0],prepend=np.uint32(0)),4)
integer(abbr[:,1],3)
print('pools + indices',out.tell(),flush=True)

def lm(root, start, budgets, mask):
    levels=[]
    joint=-root[:,2 if start==10 else 1].view('f')
    parent_start=root[:,1 if start==10 else 0]
    for i,budget in enumerate(budgets):
        branch=i+1<len(budgets)
        raw=read(start+i,2 if branch else 1)
        tag=raw[:-1,0] if branch else raw[:,0]
        symbol=tag>>11
        parent=np.repeat(np.arange(len(parent_start)-1,dtype='u4'),np.diff(parent_start).astype(int))
        assert len(parent)==len(tag)
        lp=(tag&2047).astype('f')/64
        joint=joint[parent]+lp
        if start==10: joint[~mask[symbol]]=np.inf
        chosen=top(joint,budget)
        levels.append([parent,symbol,lp,chosen])
        if branch: parent_start=raw[:,1]>>6
    # Retain every required prefix. Reassign deleted conditional mass to backoff.
    for i in reversed(range(len(levels))):
        parent,symbol,lp,chosen=levels[i]
        if i: levels[i-1][3][parent[chosen]]=True
        else: chosen &= mask[parent]
    for i,(parent,symbol,lp,chosen) in enumerate(levels):
        if i==0:
            sel=mask[:-1]
            bow=root[:-1,3 if start==10 else 2].view('f')
        else:
            sel=levels[i-1][3]
            bow=-(read(start+i-1,2)[:-1,1]&63).astype('f')/12
        counts=np.bincount(parent[chosen],minlength=len(sel))[sel]
        removed=np.bincount(parent[~chosen],weights=np.exp(-lp[~chosen]),minlength=len(sel))[sel]
        updated=np.minimum(0,np.log(np.exp(bow[sel])+removed)).astype('f')
        if not i:
            r=root[mask]
            count(len(r))
            integer(np.r_[counts,0].astype('u4'),4)
            if start==10:
                for j in (2,4): quant(r[:,j].view('f'))
                integer(r[:,5],4)
            else: frame(r[:,1])
            quant(np.r_[updated,np.float32(0)])
        else:
            assert counts.max()<65536
            integer(counts.astype('u4'),2)
            frame(np.rint(-12*updated).astype('u1'))
        s=symbol[chosen]
        if start==10: s=ids[s]
        count(len(s))
        integer(s,3 if start==10 else 2)
        quant(lp[chosen])
        print('section',start+i,'edges',len(s),'cumulative bytes',out.tell(),flush=True)

c=read(6,3)
lm(c,7,limits[1:4],np.ones(len(c),bool))
w[~keep,2]=np.float32(-np.inf).view('u4')
lm(w,10,limits[4:],keep)
out.close()
