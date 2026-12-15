"""Rules module for the Balatro round-1 solver.

Cards are "types" (rank, suit). rank: 2..14 (11=J, 12=Q, 13=K, 14=A); suit: 0..3 (S, H, C, D).
A deck is a dict type -> copy count (1 everywhere except Checkered / Erratic).

Everything here is deliberately simple and independent of the solver, so it can serve
as the ground truth that the fast code is tested against.
"""
from collections import Counter
from itertools import combinations
import random

RANK_NAMES = {2: "2", 3: "3", 4: "4", 5: "5", 6: "6", 7: "7", 8: "8", 9: "9",
              10: "T", 11: "J", 12: "Q", 13: "K", 14: "A"}
SUIT_NAMES = "SHCD"


def chips(rank):
    if rank <= 10:
        return rank
    return 11 if rank == 14 else 10


def card_str(c):
    return RANK_NAMES[c[0]] + SUIT_NAMES[c[1]]


def parse(s):
    """'QS JH TC 9D 8S' -> list of types."""
    inv_r = {v: k for k, v in RANK_NAMES.items()}
    return [(inv_r[t[0]], SUIT_NAMES.index(t[1])) for t in s.split()]


# (base chips, base mult), Balatro level-1 values
HANDS = {
    "High Card": (5, 1), "Pair": (10, 2), "Two Pair": (20, 2), "Three of a Kind": (30, 3),
    "Straight": (30, 4), "Flush": (35, 4), "Full House": (40, 4), "Four of a Kind": (60, 7),
    "Straight Flush": (100, 8), "Five of a Kind": (120, 12), "Flush House": (140, 14),
    "Flush Five": (160, 16),
}


def _is_straight(ranks):
    rs = sorted(set(ranks))
    if len(rs) != 5 or len(ranks) != 5:
        return False
    if rs[-1] - rs[0] == 4:
        return True
    return rs == [2, 3, 4, 5, 14]          # A low; no wraparound (Q-K-A-2-3 is not a straight)


def evaluate(played):
    """Balatro hand evaluation of 1..5 played cards.
    Returns (hand name, scoring cards, chips, mult) with no jokers / enhancements."""
    assert 1 <= len(played) <= 5
    ranks = [c[0] for c in played]
    cnt = Counter(ranks)
    mult_sorted = sorted(cnt.values(), reverse=True)
    flush = len(played) == 5 and len({c[1] for c in played}) == 1
    straight = _is_straight(ranks)

    if flush and mult_sorted[0] == 5:
        name, scoring = "Flush Five", list(played)
    elif flush and mult_sorted == [3, 2]:
        name, scoring = "Flush House", list(played)
    elif mult_sorted[0] == 5:
        name, scoring = "Five of a Kind", list(played)
    elif flush and straight:
        name, scoring = "Straight Flush", list(played)
    elif mult_sorted[0] == 4:
        r = next(k for k, v in cnt.items() if v == 4)
        name, scoring = "Four of a Kind", [c for c in played if c[0] == r]
    elif mult_sorted == [3, 2]:
        name, scoring = "Full House", list(played)
    elif flush:
        name, scoring = "Flush", list(played)
    elif straight:
        name, scoring = "Straight", list(played)
    elif mult_sorted[0] == 3:
        r = next(k for k, v in cnt.items() if v == 3)
        name, scoring = "Three of a Kind", [c for c in played if c[0] == r]
    elif mult_sorted[:2] == [2, 2]:
        rs = {k for k, v in cnt.items() if v == 2}
        name, scoring = "Two Pair", [c for c in played if c[0] in rs]
    elif mult_sorted[0] == 2:
        r = next(k for k, v in cnt.items() if v == 2)
        name, scoring = "Pair", [c for c in played if c[0] == r]
    else:
        # highest card scores; ties between equal ranks don't matter for chips
        name, scoring = "High Card", [max(played, key=lambda c: c[0])]
    base_c, base_m = HANDS[name]
    return name, scoring, base_c + sum(chips(c[0]) for c in scoring), base_m


def score(played, plasma=False):
    """Exact score. Plasma: ((c+m)/2)^2 (returned as a float)."""
    _, _, c, m = evaluate(played)
    return ((c + m) / 2) ** 2 if plasma else c * m


def wins(played, plasma=False, target=None):
    """Integer-exact win test. Plasma wins iff c+m >= 49 (48 -> 576, 49 -> 600.25)."""
    _, _, c, m = evaluate(played)
    if plasma:
        return c + m >= 49
    return c * m >= (300 if target is None else target)


# --------------------------------------------------------------------------- problems

class Problem:
    def __init__(self, name, deck, hand_size, discards, plasma=False, target=300):
        self.name, self.deck, self.hand_size = name, dict(deck), hand_size
        self.discards, self.plasma, self.target = tuple(discards), plasma, target
        self.types = sorted(self.deck)               # vertex order used everywhere
        self.index = {t: i for i, t in enumerate(self.types)}
        self.counts = [self.deck[t] for t in self.types]

    def wins(self, played):
        return wins(played, self.plasma, self.target)

    @property
    def n_cards(self):
        return sum(self.counts)

    def __repr__(self):
        return f"Problem({self.name}, {len(self.types)} types / {self.n_cards} cards, hand {self.hand_size})"


def _std_deck(ranks=range(2, 15), suits=range(4)):
    return {(r, s): 1 for r in ranks for s in suits}


def standard():
    return Problem("Standard", _std_deck(), 8, (2, 3, 4))


def painted():
    return Problem("Painted", _std_deck(), 10, (2, 3))


def abandoned():
    return Problem("Abandoned", _std_deck(ranks=[r for r in range(2, 15) if r not in (11, 12, 13)]), 8, (2, 3))


def checkered():
    return Problem("Checkered", {(r, s): 2 for r in range(2, 15) for s in (0, 1)}, 8, (2, 3))


def plasma():
    return Problem("Plasma", _std_deck(), 8, (2, 3), plasma=True)


def erratic(seed):
    """Erratic: every one of the 52 cards is an independent uniform random rank and suit."""
    rng = random.Random(seed)
    deck = Counter((rng.randint(2, 14), rng.randrange(4)) for _ in range(52))
    return Problem(f"Erratic[{seed}]", deck, 8, (2, 3))


ALL_FIXED = [standard, painted, abandoned, checkered, plasma]
