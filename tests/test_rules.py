"""Scoring thresholds of the first blind, and closed-form edge counts of the win hypergraphs.

Run: .venv/bin/python tests/test_rules.py (or pytest). The first run builds cache/edges_*.pkl (~20 s)."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))   # repo root
from rules import parse, score, wins, evaluate, standard, abandoned, plasma, checkered
import hypergraph as hg


def check(cards, expect_score, expect_win, plasma_rule=False, problem=None):
    c = parse(cards)
    s = score(c, plasma_rule)
    w = problem.wins(c) if problem else wins(c, plasma_rule)
    assert s == expect_score, (cards, s, expect_score)
    assert w == expect_win, (cards, w)


def test_thresholds():
    check("QS JH TC 9D 8S", 308, True)
    check("JS TH 9C 8D 7S", 296, False)
    check("AS KS QS JS 2S", 312, True)
    check("QC 9C 8C 4C 2C", 272, False)
    check("9S 9H 9C 4D 4S", 300, True)        # exactly the target counts as a win
    check("9S 9H 9C 3D 3S", 292, False)       # (40 + 33) * 4
    check("2S 2H 2C 2D", 476, True)
    check("AS AH AC", 189, False)
    check("TS 9H 8C 7D 6S", 280, False, problem=abandoned())
    check("8S 8H 6C 6D", 625.0, True, plasma_rule=True)
    check("7S 7H 6C 6D", 576.0, False, plasma_rule=True)
    # straights at the threshold, A-low, no wraparound, straight flush
    check("KS QH JC TD 9S", 316, True)
    check("AS KH QC JD TS", 324, True)
    check("5S 4H 3C 2D AS", 220, False)       # A-low straight
    check("3S 2H AC KD QS", 5 * 1 + 11, False)  # no wraparound: high card A
    check("6S 5S 4S 3S 2S", (100 + 20) * 8, True)


def test_edge_counts():
    # Standard at 300: closed-form counts, independent of the brute-force builder
    from itertools import combinations
    from rules import chips
    ranks = range(2, 15)
    flush = sum(1 for c in combinations(ranks, 5) if sum(map(chips, c)) >= 40) * 4
    sf = 10 * 4
    sf_qual = sum(1 for lo in range(1, 11)
                  if sum(chips(14 if r == 1 else r) for r in range(lo, lo + 5)) >= 40) * 4
    fh = sum(4 * 6 for t in ranks for q in ranks if t != q and 3 * chips(t) + 2 * chips(q) >= 35)
    straights = 3 * 4 ** 5
    e = hg.edges_for(standard())
    by = hg.classify(standard(), e)
    assert by["Four of a Kind"] == 13
    assert by["Full House"] == fh
    assert by["Straight Flush"] == sf
    assert by["Flush"] == flush - sf_qual
    assert by["Straight"] == straights - 12
    # every card lies in some edge (no dead cards in a fresh deck)
    for f in (standard, abandoned, plasma, checkered):
        p = f()
        assert set(i for e in hg.edges_for(p) for i in e) == set(range(len(p.types)))


if __name__ == "__main__":
    test_thresholds()
    test_edge_counts()
    print("rules OK")
