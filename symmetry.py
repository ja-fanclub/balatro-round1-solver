"""Exact symmetry: the automorphism group of the win hypergraph, computed with bliss.

A permutation of card types is a TRUE equivalence of the whole game iff it preserves copy
counts and maps the family of minimal winning multisets onto itself: draws are uniform,
so V(sigma H, sigma D, d) = V(H, D, d). bliss returns the full group, including any symmetry
nobody thought to derive by hand.
"""
from collections import Counter
import igraph as ig

import hypergraph as hg


def incidence_graph(p, edges):
    T = len(p.types)
    colors = [100 + c for c in p.counts]          # types: coloured by copy count
    links = []
    for ei, e in enumerate(edges):
        ev = T + ei
        colors.append(1)
    nxt = T + len(edges)
    for ei, e in enumerate(edges):
        ev = T + ei
        for t, k in Counter(e).items():
            if k == 1:
                links.append((ev, t))
            else:                                  # multiplicity k -> coloured link node
                colors.append(10 + k)
                links += [(ev, nxt), (nxt, t)]
                nxt += 1
    g = ig.Graph(n=nxt, edges=links)
    return g, colors


def automorphisms(p, edges=None):
    """Returns (group order, generators as permutations of type indices)."""
    edges = hg.edges_for(p) if edges is None else edges
    g, colors = incidence_graph(p, edges)
    T = len(p.types)
    order = g.count_automorphisms(sh="fl", color=colors)
    gens = [tuple(perm[:T]) for perm in g.automorphism_group(sh="fl", color=colors)]
    for s in gens:
        assert preserves(p, edges, s)
    return int(order), gens


def preserves(p, edges, perm):
    es = set(edges)
    if any(p.counts[i] != p.counts[perm[i]] for i in range(len(perm))):
        return False
    return all(tuple(sorted(perm[i] for i in e)) in es for e in edges)


def closure(gens, n, limit=200000):
    ident = tuple(range(n))
    elems, frontier = {ident}, [ident]
    while frontier:
        nf = []
        for a in frontier:
            for g in gens:
                b = tuple(g[a[i]] for i in range(n))
                if b not in elems:
                    elems.add(b)
                    nf.append(b)
                    if len(elems) > limit:
                        raise ValueError("group too large to enumerate")
        frontier = nf
    return sorted(elems)


def cycles(perm):
    seen, out = set(), []
    for i in range(len(perm)):
        if i not in seen:
            c, j = [], i
            while j not in seen:
                seen.add(j)
                c.append(j)
                j = perm[j]
            out.append(c)
    return out


def _poly_mul(a, b, cap):
    out = [0] * (cap + 1)
    for i, x in enumerate(a):
        if x:
            for j, y in enumerate(b):
                if i + j > cap:
                    break
                out[i + j] += x * y
    return out


def fixed_hands(p, perm, h):
    """Number of hand multisets of size h (count of each type <= its copies) fixed by perm."""
    poly = [1] + [0] * h
    for c in cycles(perm):
        L, cnt = len(c), p.counts[c[0]]
        f = [0] * (h + 1)
        for j in range(cnt + 1):
            if j * L <= h:
                f[j * L] = 1
        poly = _poly_mul(poly, f, h)
    return poly[h]


def burnside(p, elems, h):
    """Exact number of orbits of opening hands (multisets of types) under the group."""
    tot = sum(fixed_hands(p, g, h) for g in elems)
    assert tot % len(elems) == 0
    return tot // len(elems)


def describe(p, perm):
    """Human-readable non-trivial cycles of a type permutation."""
    from rules import card_str
    return " ".join("(" + " ".join(card_str(p.types[i]) for i in c) + ")"
                    for c in cycles(perm) if len(c) > 1)
