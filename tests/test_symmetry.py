"""Symmetry groups of the win hypergraphs: orders, invariance of every element, exact orbit counts.

Run: .venv/bin/python tests/test_symmetry.py (or pytest)."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))   # repo root
import rules
import hypergraph as hg
import symmetry as sy

EXPECTED = {  # name: (|G|, exact orbits of opening hands by Burnside)
    "Standard": (144, 11232816),
    "Painted": (144, 194538058),
    "Abandoned": (24, 3395160),
    "Checkered": (12, 1967231),
    "Plasma": (24, 32819436),
}


def test_groups():
    for f in rules.ALL_FIXED:
        p = f()
        e = hg.edges_for(p)
        order, gens = sy.automorphisms(p, e)
        elems = sy.closure(gens, len(p.types))
        assert len(elems) == order == EXPECTED[p.name][0], p.name
        assert all(sy.preserves(p, e, g) for g in elems)          # every element, not just gens
        assert sy.burnside(p, elems, p.hand_size) == EXPECTED[p.name][1], p.name


def test_tjq_claim_and_its_failure_on_plasma():
    # T/J/Q are interchangeable at 300, K is not; on Plasma no rank symmetry survives
    p = rules.standard(); e = hg.edges_for(p)
    swap = lambda a, b: tuple(p.index[(b if r == a else a if r == b else r, s)] for r, s in p.types)
    assert sy.preserves(p, e, swap(10, 12)) and sy.preserves(p, e, swap(11, 12))
    assert not sy.preserves(p, e, swap(12, 13))
    q = rules.plasma(); eq = hg.edges_for(q)
    assert not sy.preserves(q, eq, swap(10, 11))


def test_erratic_decks_have_no_symmetry():
    # random deck contents break every suit and rank symmetry (seeds 0-2)
    for seed in range(3):
        order, _ = sy.automorphisms(rules.erratic(seed))
        assert order == 1, seed


if __name__ == "__main__":
    test_groups()
    test_tjq_claim_and_its_failure_on_plasma()
    test_erratic_decks_have_no_symmetry()
    print("symmetry OK")
