# Re-score racing configs against exact 2-discard values (results/exact2_*_summary.txt, exactK_race_choices.txt)
import glob, os
D=os.path.dirname(os.path.abspath(__file__))
best={}
for f in glob.glob(f'{D}/exact2_*summary.txt'):
    for l in open(f):
        p=l.split(); best[p[0]]=float(p[1])
ek={}
for l in open(f'{D}/exactK_race_choices.txt'):
    h,k,v=l.split(); ek[(h,k)]=float(v)
def rows(f):
    return [l.split() for l in open(f) if not l.startswith('#') and len(l.split())==6]
print(f"{'config':10s} {'s/open':>7s} {'mean regret':>11s} {'max regret':>10s} {'#optimal':>8s} {'value err mean':>14s} {'max|err|':>8s}  (pts)")
for name in ['C','CC','CCn','B','BC','BCn','A','D','ref2000']:
    f=f'{D}/history/race_cfg_{name}.txt' if name!='ref2000' else f'{D}/history/reference_top10x2000.txt'
    R=rows(f); reg=[];err=[];t=[]
    for H,v,K,sec,_,_ in R:
        reg.append(100*(best[H]-ek[(H,K)])); err.append(100*(float(v)-best[H])); t.append(float(sec))
    n=len(R)
    print(f"{name:10s} {sum(t)/n:7.2f} {sum(reg)/n:11.3f} {max(reg):10.3f} {sum(r<1e-9 for r in reg):5d}/{n} {sum(err)/n:+14.3f} {max(map(abs,err)):8.3f}")
