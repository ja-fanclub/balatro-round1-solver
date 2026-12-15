import glob, collections, statistics as st, sys
def cards(m): return [i for i in range(52) if m>>i&1]
def keys(K,X):
    kc=cards(K); xc=cards(X)
    suitKX=tuple(sorted(sum(1 for c in kc+xc if c%4==s) for s in range(4)))   # unordered suit totals
    suitX_rel=tuple(sum(1 for c in xc if c%4==s) for s in range(4))          # ordered (suits differ relative to K)
    rc=collections.Counter(c//4 for c in kc+xc)
    pat=tuple(sorted(rc.values(),reverse=True))                             # rank multiplicity pattern
    paired_hi=tuple(sorted((v, r>=8) for r,v in rc.items() if v>=2))         # pairs+ with high/low rank flag
    return {'suit_totals':suitKX,'suitX':suitX_rel,'rank_pattern':pat,'pairs_hi':paired_hi,
            'suitX+pattern':(suitX_rel,pat),'suitX+pairs_hi':(suitX_rel,paired_hi),
            'maxsuit+pattern':(max(suitKX),pat)}
res=collections.defaultdict(list)
for f in sorted(glob.glob(sys.argv[1]+'/s*.txt')):
    H,K=map(int,open(f[:-4]+'.hk').read().split())
    rows=[l.split() for l in open(f)]
    rows=[(int(x),int(w),float(v)) for x,w,v in rows if w=='0']
    A=rows[::2]; B=rows[1::2]
    vb=[v for _,_,v in B]; var=st.pvariance(vb)
    if var<1e-9: continue
    for name in keys(K,A[0][0]):
        g=collections.defaultdict(list)
        for x,_,v in A: g[keys(K,x)[name]].append(v)
        mu={k:sum(v)/len(v) for k,v in g.items()}; gm=sum(v for *_,v in A)/len(A)
        resid=[v-mu.get(keys(K,x)[name],gm) for x,_,v in B]
        r2=1-sum(r*r for r in resid)/len(resid)/var
        res[name].append((r2,len(g)))
    res['_var'].append((var,0))
print('cond. variance of V1 (no immediate win): median %.4f'%st.median(v for v,_ in res['_var']))
for k,v in res.items():
    if k=='_var': continue
    r=[a for a,_ in v]; print(f'{k:16s} R2 median {st.median(r):.3f}  min {min(r):.3f}  max {max(r):.3f}   strata median {st.median(n for _,n in v):.0f}')
