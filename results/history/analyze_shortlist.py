import numpy as np, glob
d=np.array([[float(t) for t in l.split()] for f in ('results/actions_9openings_200samples.txt','/tmp/act2_b.txt') for l in open(f) if len(l.split())==11])
ops=[H for H in np.unique(d[:,0]) if (d[:,0]==H).sum()==218 and d[d[:,0]==H][:,6].max()<0.9999]
print(len(ops),"complete non-trivial openings; values:", np.round([d[d[:,0]==H][:,6].max() for H in ops],3))
for name,col in (('p0 = P(win after this draw)',3),('p+1',4),('p+3',5)):
    print(name)
    for S in (1,3,5,10,20,40):
        reg=[]
        for H in ops:
            x=d[d[:,0]==H]; v=x[:,6]; top=np.argsort(-x[:,col])[:S]
            reg.append(v.max()-v[top].max())
        reg=np.array(reg)
        print(f"   shortlist {S:3d}: mean regret {reg.mean():.4f}  max {reg.max():.4f}  best kept in {np.mean(reg<1e-9)*100:.0f}%")
