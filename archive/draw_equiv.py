r"""Measure how much exact ("true") equivalence exists among DRAWS at chance nodes.

At an afterstate (K kept, R = remaining deck, m cards to draw, d' discards left after the
draw), two draws X, X' are exactly equivalent if some permutation sigma of R that fixes K
(setwise), maps the RELEVANT family onto itself and sends X to X'. Relevant family:
  d' = 0 (last draw):  F_K = { e \ K : e live, |e \ K| <= m }     (only completion matters)
  d' >= 1:             all live edges inside K u R                   (future still open)
We measure three nested groups:
  G_stab  - stabiliser of (K, R) in the global group G (what a global canonicaliser gives)
  Twins   - product of symmetric groups on "twin" classes (cards whose swap is an automorphism);
            cheap to compute, and enumeration over class counts is a multinomial sum
  G_local - the full automorphism group of the relevant family fixing K (bliss)
and report the number of draw classes each gives versus C(|R|, m).
"""
import random
import sys
from math import comb, prod, factorial
from collections import defaultdict

import igraph as ig

import rules
import hypergraph as hg
import symmetry as sy


def relevant_family(edges, K, R, m, last):
    KR = K | R
    fam = set()
    for e in edges:
        if e <= KR:
            c = e - K
            if not c:
                return None                      # K already wins
            if last and len(c) > m:
                continue
            fam.add(frozenset(c) if last else e)
    return fam


def twin_classes(fam, R):
    """Exact twin classes: r ~ r' iff the transposition (r r') maps fam onto itself."""
    inc = defaultdict(list)
    for f in fam:
        for x in f:
            inc[x].append(f)
    dead = [r for r in R if r not in inc]
    live = sorted(r for r in R if r in inc)

    def swap_ok(a, b):
        for f in inc[a]:
            if b not in f and (f - {a}) | {b} not in fam:
                return False
        for f in inc[b]:
            if a not in f and (f - {b}) | {a} not in fam:
                return False
        return True

    # cheap pre-bucketing: twins must have the same degree and same edge-size profile
    bucket = defaultdict(list)
    for r in live:
        bucket[(len(inc[r]), tuple(sorted(len(f) for f in inc[r])))].append(r)
    classes = []
    for _, rs in bucket.items():
        reps = []
        for r in rs:
            for cl in reps:
                if swap_ok(cl[0], r):
                    cl.append(r)
                    break
            else:
                reps.append([r])
        classes += reps
    if dead:
        classes.append(dead)
    return classes


def n_class_vectors(sizes, m):
    """Number of draw classes when each twin class only matters through its count."""
    poly = [1] + [0] * m
    for n in sizes:
        new = [0] * (m + 1)
        for i, x in enumerate(poly):
            if x:
                for k in range(0, min(n, m - i) + 1):
                    new[i + k] += x
        poly = new
    return poly[m]


def local_group_order(fam, K, R):
    """|Aut(fam)| restricted to permutations fixing K pointwise and R setwise (bliss)."""
    verts = sorted(K | R)
    idx = {v: i for i, v in enumerate(verts)}
    kk = sorted(K)
    colors = [10 + kk.index(v) if v in K else 1 for v in verts]   # K fixed pointwise
    links = []
    n = len(verts)
    for f in fam:
        colors.append(2)
        links += [(n, idx[x]) for x in f]
        n += 1
    g = ig.Graph(n=n, edges=links)
    return g.count_automorphisms(sh="fl", color=colors)


def orbits_under_twins_exact(sizes, m):
    return n_class_vectors(sizes, m)


def stabiliser_order(elems, K, R):
    return sum(1 for g in elems
               if all(g[k] in K for k in K) and all(g[r] in R for r in R))


def sample(p, n_samples=40, seed=0, mode="opening", last=True):
    rng = random.Random(seed)
    edges = [frozenset(e) for e in hg.edges_for(p)]
    order, gens = sy.automorphisms(p)
    elems = sy.closure(gens, len(p.types))
    N = len(p.types)
    rows = []
    while len(rows) < n_samples:
        cards = list(range(N))
        rng.shuffle(cards)
        removed = set(cards[:5]) if mode == "after_one_discard" else set()
        H = set(cards[5:5 + p.hand_size]) if removed else set(cards[:p.hand_size])
        R = set(range(N)) - H - removed
        # a "sensible" keep: random 3..7 cards of the hand (mix of keep sizes)
        k = rng.randint(3, 7)
        K = set(rng.sample(sorted(H), k))
        m = p.hand_size - k
        R = R | (H - K) if False else R          # discarded cards leave play; R excludes them
        fam = relevant_family(edges, K, R, m, last)
        if fam is None:
            continue
        cls = twin_classes(fam, R)
        raw = comb(len(R), m)
        tw = n_class_vectors([len(c) for c in cls], m)
        twin_order = prod(factorial(len(c)) for c in cls)
        loc = local_group_order(fam, K, R)
        stab = stabiliser_order(elems, K, R)
        n_dead = sum(1 for r in R if not any(r in f for f in fam))
        rows.append(dict(k=k, m=m, raw=raw, twin_classes=tw, ratio=raw / tw, n_cls=len(cls),
                         n_dead=n_dead, twin_order=twin_order, local=loc, stab=stab,
                         extra=loc // twin_order if loc % twin_order == 0 else loc / twin_order))
    return rows


if __name__ == "__main__":
    import statistics as st
    p = rules.standard()
    for mode in ("opening", "after_one_discard"):
        for last in (True, False):
            rows = sample(p, n_samples=int(sys.argv[1]) if len(sys.argv) > 1 else 30,
                          mode=mode, last=last)
            print(f"\n== Standard, {mode}, {'LAST draw (d\'=0)' if last else 'draw with discards left (d\'>=1)'}")
            for m in sorted({r['m'] for r in rows}):
                rs = [r for r in rows if r["m"] == m]
                print(f"  m={m} n={len(rs):2d}  raw draws={rs[0]['raw']:>8}  "
                      f"twin-classes median={st.median(r['twin_classes'] for r in rs):>9.0f}  "
                      f"reduction median={st.median(r['ratio'] for r in rs):8.1f}x  "
                      f"dead cards median={st.median(r['n_dead'] for r in rs):4.0f}  "
                      f"|G_stab| med={st.median(r['stab'] for r in rs):.0f}  "
                      f"local/twins med={st.median(r['extra'] for r in rs):.0f}")
