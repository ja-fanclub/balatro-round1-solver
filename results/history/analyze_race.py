import numpy as np
ref={}
for f in ('/tmp/ref_a.txt','/tmp/ref_b.txt'):
    for l in open(f):
        if l.startswith('#cand'):
            _,H,K,m,v,_a=l.split(); ref.setdefault(H,{})[K]=float(v)
print("reference best values:", [round(max(r.values()),3) for r in ref.values()])
print(f"{'config':8s} {'s/opening':>9s} {'V1 calls':>9s} {'mean regret':>11s} {'max regret':>10s} {'value err (mean, max |.|)':>26s}")
for name,desc in (('CCn','C+cond, new exact speedups'),('BCn','B+cond, new exact speedups'),('CC','C + conditional sampling'),('BC','B + conditional sampling'),('C','short 3, 16-128 samples, top-3 keeps'),('B','short 5, 32-256, top-5'),('A','short 10, 32-512, top-8'),('D','short 10, 64-1024, exact V1')):
    rows=[l.split() for l in open(f'/tmp/cfg_{name}.txt')]
    reg=[];err=[];t=[];calls=[]
    for H,v,K,sec,nu,c in rows:
        r=ref[H]; best=max(r.values())
        reg.append(best-r[K]); err.append(float(v)-best); t.append(float(sec)); calls.append(int(c))
    reg=np.array(reg);err=np.array(err)
    print(f"{name} {desc}\n         {np.mean(t):9.2f} {np.mean(calls):9.0f} {reg.mean():11.4f} {reg.max():10.4f}   {err.mean():+.4f}, {np.abs(err).max():.4f}")
