"""Spherical k-means on Hellinger features of left/right neighbour distributions.

Only .dat files produced from the training partition are used. There is no
supervised part in the class induction or in fitting the conditional tables.
"""
from pathlib import Path
import argparse
import numpy as np

K = 192
F = 256
NCHAR, NWORD = 8192, 49152
counts = np.dtype([('k','<u8'),('total','<u4'),('chat','<u4')])
idx_type = np.dtype([('rank','<u2'),('category','u1'),('register','i1')])


def chunks(path):
    with path.open('rb') as f:
        while len(data:=np.fromfile(f,counts,count=1024*1024)):
            yield data


def normalize(x):
    norm = np.sqrt(np.einsum('ij,ij->i',x,x))
    x /= np.maximum(norm,.001)[:,None]
    return x


def kmeans(x, weights, groups):
    rng = np.random.default_rng(303)
    n = len(x)
    if n<=groups:
        return np.arange(n,dtype='int32')
    active = min(n,60000)
    y=x[:active]
    w=weights[:active]
    picks = rng.choice(active, size=groups, replace=False,p=w/w.sum())
    centers=y[picks].copy()
    for _ in range(24):
        label=(y@centers.T).argmax(axis=1)
        # The one-hot product computes the weighted sum per cluster.
        which=np.zeros((groups,active),dtype='float32')
        which[label,np.arange(active)]=w
        centers=normalize(which@y)
    return np.concatenate([(x[i:i+32768]@centers.T).argmax(axis=1)
                           for i in range(0,n,32768)])


def group(folder,kind,bits,limit):
    data=np.fromfile(folder/(kind+'1.dat'),'<u4').reshape(-1,5)
    count=data[:,0].astype('float64')
    chat=data[:,1].astype('float64')
    mass=count+3*chat
    order=np.argsort(-mass,kind='stable')
    order=order[(order>=4)&(mass[order]>=20)]
    rank=np.full(len(mass),len(order),dtype='int32')
    rank[order]=np.arange(len(order))
    # Dense columns for the most informative common contexts. A separate
    # column encodes a sentence edge, including short chat messages.
    column=np.minimum(rank,F)
    column[1:3]=F-1
    column[order[F-1:F]]=F
    z=np.zeros((len(order),F*2),dtype='float32')
    for part in chunks(folder/(kind+'2.dat')):
        a=(part['k']>>bits).astype('int32')
        b=(part['k']&((1<<bits)-1)).astype('int32')
        v=part['total'].astype('float32')+3*part['chat']
        for src,dst,off in [(a,b,0),(b,a,F)]:
            i,j=rank[src],column[dst]
            good=(j<F)&(i<len(order))
            # One count per directed pair, hence no duplicate indices here.
            z[i[good],j[good]+off]=v[good]
    np.sqrt(z,out=z)
    normalize(z[:,:F])
    normalize(z[:,F:])
    normalize(z)
    locked=min(16,len(order))
    w=np.minimum(20,(mass[order[locked:]]/200)**.35).astype('float32')
    labels=kmeans(z[locked:],w,K-3-locked)
    table=np.zeros(len(count),dtype=idx_type)
    table['category'][order[:locked]]=np.arange(3,3+locked)
    table['category'][order[locked:]]=labels+3+locked
    # Unknowns use class 0. Sentence boundaries are always distinct.
    table['category'][[1,2]]=1,2
    frequent=np.r_[1,2,order][:limit-1]
    table['rank'][frequent]=np.arange(1,len(frequent)+1)
    p=chat[4:].sum()/max(1,count[4:].sum())
    if p>0:
        bias=np.log((chat+p*50)/((count+50)*p))
        table['register']=np.clip(np.round(bias*24),-120,120).astype('int8')
        table['register'][:4]=0
    table.tofile(folder/(kind+'.cid'))
    print(kind,'clustered',len(order),'symbols',len(np.unique(table['category'])),'groups',flush=True)


def ratio(v):
    return np.clip(np.rint(16*np.log(np.maximum(v,1.e-9))),-127,127).astype('i1')


def finish(folder,model):
    """Estimate log-likelihood ratios with empirical-Bayes shrinkage."""
    def encode(f,kind,limit):
        ids=np.fromfile(folder/(kind+'.cid'),idx_type)
        if kind=='w':
            wt=np.fromfile(folder/'w1.dat','<u4').reshape(-1,5)
            # Derive the correspondence from the builder's own remap.
            remap=np.fromfile(folder/'word_ids.dat','<u4')
            if len(remap)!=len(wt) or len(wt)!=len(ids):
                raise ValueError('lexicon mismatch')
            ids=ids[(remap!=0)|(np.arange(len(ids))==0)]
        np.array([len(ids),limit],dtype='<u4').tofile(f)
        ids.tofile(f)
        def raw(name,shape):
            return np.fromfile(folder/(kind+'-'+name+'.raw'),'<u8').reshape(shape).astype('float64')
        two=raw('two',(K,K))
        three=raw('three',(K,K,K))
        out=raw('out',(limit,K))
        inc=raw('in',(limit,K))
        px=(two.sum(1)+10)/(two.sum()+10*K)
        py=(two.sum(0)+10)/(two.sum()+10*K)
        p2=(two+200*py)/(two.sum(1,keepdims=True)+200)
        ratio(p2/py).tofile(f)
        # Trigram information that has not already been supplied by the bigram.
        p3=(three+180*p2)/(three.sum(2,keepdims=True)+180)
        ratio(p3/p2).tofile(f)
        # Smooth a sparse word -> class row with its parent class's row.
        parent=np.zeros(limit,dtype=int)
        parent[ids['rank']]=ids['category']
        parent[0]=0
        q2=(two.T+200*px)/(two.sum(0)[:,None]+200)
        for mat,backoff in [(out,p2),(inc,q2)]:
            p=(mat+150*backoff[parent])/(mat.sum(1,keepdims=True)+150)
            buf=ratio(p/backoff[parent])
            buf[0]=0
            buf.tofile(f)
        print(kind,'counts',int(two.sum()),int(three.sum()),flush=True)
    with model.open('wb') as f:
        f.write(b'HLC1')
        np.array([K],dtype='<u4').tofile(f)
        encode(f,'c',NCHAR)
        encode(f,'w',NWORD)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('counts',type=Path)
    parser.add_argument('--pack',type=Path,metavar='HLC')
    a=parser.parse_args()
    if a.pack: finish(a.counts,a.pack)
    else:
        group(a.counts,'c',15,NCHAR)
        group(a.counts,'w',21,NWORD)
