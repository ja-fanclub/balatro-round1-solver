# Category-8 key canonicalisation analysis (RULE 0, Standard). Input: dump lines
#   m km rm p0..p12 value states    (p_r = kc | rc<<3, all suits incl. s; km/rm = suit-s masks, bit r-2)
import sys, collections
CHIP=[None,None,2,3,4,5,6,7,8,9,10,10,10,10,11]
def chip(r): return CHIP[r]
WINDOWS=[(8,9,10,11,12),(9,10,11,12,13),(10,11,12,13,14)]
def u_needs(kc, rc, m):
    """per rank: max deck cards of that rank needed by some reachable U-edge (-1: rank in no reachable edge)"""
    need={r:-1 for r in range(2,15)}
    def upd(r,n): need[r]=max(need[r],n)
    for r in range(2,15):                                    # quads
        n=max(0,4-kc[r])
        if n<=rc[r] and n<=m: upd(r,n)
    for t in range(2,15):                                    # full houses 3t+2p>=35
        nt=max(0,3-kc[t])
        if nt>rc[t]: continue
        for p in range(2,15):
            if p==t or 3*chip(t)+2*chip(p)<35: continue
            np_=max(0,2-kc[p])
            if np_>rc[p] or nt+np_>m: continue
            upd(t,nt); upd(p,np_)
    for w in WINDOWS:                                        # straights (any suit)
        ns={r:(0 if kc[r]>0 else 1) for r in w}
        if any(ns[r]>rc[r] for r in w) or sum(ns.values())>m: continue
        for r in w: upd(r,ns[r])
    return need
def canon(line, level):
    f=line.split(); m=int(f[0]); km=int(f[1]); rm=int(f[2]); p=[int(x) for x in f[3:16]]
    kc={r:p[r-2]&7 for r in range(2,15)}; rc={r:p[r-2]>>3 for r in range(2,15)}
    if level==0: return (m,km,rm,tuple(p))
    need=u_needs(kc,rc,m); blanks=0; prof=[]
    for r in range(2,15):
        sk=km>>(r-2)&1; sr=rm>>(r-2)&1                       # suit-s cards stay explicit in km/rm
        ok=kc[r]-sk; orr=rc[r]-sr                            # other-suit kept / deck at rank r
        if need[r]<0: prof.append((sk,sr,0,0)); blanks+=orr  # rank in no reachable U-edge: other cards are blanks, kept count irrelevant
        elif need[r]==0 and level>=2: prof.append((sk,sr,kc[r],-1)); blanks+=orr   # kept cards matter, deck cards of r are blanks
        else: prof.append((sk,sr,kc[r],rc[r]))
    return (m,km,rm,tuple(prof),blanks)
rows=[l for l in open(sys.argv[1])]
vals=[float(l.split()[16]) for l in rows]; st=[int(l.split()[17]) for l in rows]
print(f"category-8 misses (distinct raw keys): {len(rows)}   DP states total {sum(st)}")
for level,name in [(1,'rank in no reachable U-edge -> blanks'),(2,'+ deck cards of ranks needing 0 -> blanks')]:
    g=collections.defaultdict(list)
    for l,v,s in zip(rows,vals,st): g[canon(l,level)].append((v,s))
    spread=max(max(v for v,_ in x)-min(v for v,_ in x) for x in g.values())
    saved=sum(sum(s for _,s in x[1:]) for x in g.values())
    print(f"level {level} ({name}): classes {len(g)} ({len(g)/len(rows):.3f} of raw), max value spread in class {spread:.3e}, DP states avoidable {saved/sum(st):.3f}")
