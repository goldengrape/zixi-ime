"""Preference learning via a closed-form primal polynomial kernel ridge fit.

Rows originate from --features. Never pass the evaluation data to this tool.
No gradient steps, model inference, or lexicon filtering of the reference strings.
"""
import argparse
from pathlib import Path
import numpy as np

NF = 58


def read(path):
    a = np.fromfile(path, dtype='<f4').reshape(-1, NF + 4).astype('float64')
    if len(a)==0 or not np.isfinite(a).all():
        raise ValueError('empty/nonfinite feature file')
    q = a[:, 0].astype('int64')
    if (np.diff(q)<0).any():
        raise ValueError('unordered examples')
    starts = np.r_[0, 1+np.where(np.diff(q))[0]]
    return a, starts


def pairs(a, starts, rivals=6):
    # Select hard negatives against the first minimum-edit solution. A target
    # missing from the beam is still evidence about character error rate.
    end = np.r_[starts[1:],len(a)]
    best = np.minimum.reduceat(a[:, 2], starts)
    idx = np.arange(len(a))
    is_best = a[:,2] == np.repeat(best,end-starts)
    gold = np.minimum.reduceat(np.where(is_best,idx,len(a)), starts)
    right = starts[:, None]+np.arange(rivals+1)
    valid = right < end[:,None]
    right = right.clip(max=len(a)-1)
    valid &= ~is_best[right]
    use, pos = np.nonzero(valid)
    left, right = gold[use], right[use,pos]
    weights = np.where(best[use]==0,1.0,.35)/(1+.85*pos)
    return left, right, weights


def expand(a, mean, degree):
    x = a[:, 4:]
    if degree==1:
        return x
    n = a[:, 1:2]
    z = x/n-mean
    ii, jj = np.triu_indices(NF)
    return np.hstack((x, z[:,ii]*z[:,jj]*n))


def fit(a, starts, train, degree, ridge, rivals):
    left, right, weights = pairs(a, starts, rivals)
    use = train[left]
    left, right, weights = left[use], right[use], weights[use]
    if not len(left):
        raise ValueError('no pairwise preferences')
    mean = np.mean(a[left,4:]/a[left,1:2],axis=0)
    size = NF+(NF*(NF+1)//2 if degree==2 else 0)
    gram = np.zeros((size,size))
    b = np.zeros(size)
    for off in range(0,len(left),4096):
        sl = slice(off,off+4096)
        x = expand(a[left[sl]],mean,degree)-expand(a[right[sl]],mean,degree)
        # Very easy mistakes should not dominate a regression of rank margins.
        scale = np.sqrt(weights[sl]) / np.maximum(1.,np.linalg.norm(x[:,:NF],axis=1)/8.)
        x *= scale[:,None]
        gram += x.T @ x
        b += x.T @ scale
    penalty = np.maximum(np.diag(gram), weights.sum()*.05)
    penalty[NF:]*=6
    beta = np.linalg.solve(gram + ridge*np.diag(penalty), b)
    # Flatten the centered quadratic features into an equivalent raw matrix.
    matrix = np.zeros((NF,NF))
    if degree==2:
        matrix[np.triu_indices(NF)] = beta[NF:]
    linear = beta[:NF]-(matrix+matrix.T)@mean
    return linear, matrix


def predict(a, model):
    x = a[:,4:]
    w,q = model
    return x@w + ((x@q)*x).sum(axis=1)/a[:,1]


def report(a,starts,scores,use):
    sizes = np.diff(np.r_[starts,len(a)])
    ranks = np.lexsort((-scores,a[:,0]))
    picked = ranks[starts][use[starts]]
    err = a[picked,2]
    top5 = np.minimum.reduceat(np.where(np.arange(len(a))-np.repeat(starts,sizes)<5,
                                      a[ranks,2],np.inf),starts)[use[starts]]
    return f'Q={len(picked)}  Top1={100*(err==0).mean():.3f}  Top5={100*(top5==0).mean():.3f}  CER={100*err.sum()/a[picked,1].sum():.3f}'


def save(path, model, degree):
    w, q = model
    with path.open('w') as f:
        print('HLR1', NF, NF if degree==2 else 0, file=f)
        np.savetxt(f,w[None,:],fmt='%.10g')
        if degree==2:
            np.savetxt(f,q,fmt='%.10g')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('features', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--degree', type=int, choices=(1,2), default=1)
    p.add_argument('--ridge', type=float, default=.2)
    p.add_argument('--rivals', type=int, default=6)
    p.add_argument('--scan', action='store_true')
    p.add_argument('--no-class-short', action='store_true',
                   help='mask chat-register cluster columns 38..51 for domain-invariant short words')
    args = p.parse_args()
    a,starts = read(args.features)
    if args.no_class_short:
        a[:, 4+38:4+52] = 0.0
    if args.scan:
        held = a[:,0].astype(np.int64)%5==0
        print('base', report(a,starts,a[:,3],held))
        for d in [1,2]:
            for lam in [.0005,.005,.05,.5]:
                model=fit(a,starts,~held,d,lam,args.rivals)
                print('d=',d,'lambda=',lam,report(a,starts,predict(a,model),held),flush=True)
    model = fit(a,starts,np.ones(len(a),bool),args.degree,args.ridge,args.rivals)
    print('train',report(a,starts,predict(a,model),np.ones(len(a),bool)))
    print('linear',model[0].round(4))
    save(args.output,model,args.degree)
