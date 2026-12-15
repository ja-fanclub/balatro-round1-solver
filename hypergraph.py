"""Win hypergraph: the minimal winning multisets of card types, built by brute force over
every multiset of <= 5 cards the deck allows (ground truth, no hand-derived shortcuts)."""
import os
import pickle
from collections import Counter
from itertools import combinations

from rules import Problem, card_str

CACHE = os.path.join(os.path.dirname(__file__), "cache")


def _multisets(counts, max_size):
    """Yield all sub-multisets (as sorted index tuples) of size 1..max_size."""
    n = len(counts)
    out = []

    def rec(start, cur):
        if cur:
            out.append(tuple(cur))
        if len(cur) == max_size:
            return
        for i in range(start, n):
            k = cur.count(i) if cur and cur[-1] == i else 0
            if k < counts[i]:
                cur.append(i)
                rec(i, cur)
                cur.pop()

    rec(0, [])
    return out


def _sub_multisets(ms):
    """All proper non-empty sub-multisets of a sorted tuple."""
    seen = set()
    for k in range(1, len(ms)):
        for c in combinations(ms, k):
            if c not in seen:
                seen.add(c)
                yield c


def build_edges(p: Problem):
    """Minimal winning multisets, each a sorted tuple of type indices."""
    types = p.types
    winners = []
    if all(c == 1 for c in p.counts):
        gen = (c for k in range(1, 6) for c in combinations(range(len(types)), k))
    else:
        gen = iter(sorted(_multisets(p.counts, 5), key=len))
    for ms in gen:
        if p.wins([types[i] for i in ms]):
            winners.append(ms)
    # winners are in increasing size, so a winner is minimal iff no proper sub-multiset
    # is an (earlier) minimal winner
    minimal = set()
    for ms in winners:
        if not any(s in minimal for s in _sub_multisets(ms)):
            minimal.add(ms)
    return sorted(minimal, key=lambda e: (len(e), e))


def edges_for(p: Problem):
    os.makedirs(CACHE, exist_ok=True)
    path = os.path.join(CACHE, f"edges_{p.name}.pkl")
    if os.path.exists(path):
        with open(path, "rb") as f:
            return pickle.load(f)
    e = build_edges(p)
    with open(path, "wb") as f:
        pickle.dump(e, f)
    return e


def classify(p: Problem, edges):
    """Count minimal edges by the Balatro hand type they score as."""
    from rules import evaluate
    return Counter(evaluate([p.types[i] for i in e])[0] for e in edges)


def edge_str(p, e):
    return " ".join(card_str(p.types[i]) for i in e)
