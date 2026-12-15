# Balatro round-1 solver

An optimal-play solver for the first blind of [Balatro](https://www.playbalatro.com/), plus a macOS
overlay that reads your game from a screenshot and tells you what to discard.

> Unofficial fan project, not affiliated with LocalThunk or Playstack. No game files are included:
> the overlay reads the card sprites and font from your own copy of the game at runtime.

## The question

At the start of a run (Ante 1, Small Blind, 300 chips) you're dealt 8 cards and have a few discards.
**Which cards should you discard to maximise the chance that the first hand you play clears the blind
on its own?**

The solver answers that exactly (or near-exactly, with a certified error bound or an unbiased estimate)
for the Standard, Painted, Abandoned, Checkered and Plasma decks, with 1 to 4 discards.

Some exact results for the Standard deck with 2 discards:

| Opening hand | Best keep | P(clear the blind) |
|---|---|---|
| 6♠ 8♥ 10♣ 10♦ J♠ Q♦ K♠ K♥ | 10♦ J♠ Q♦ K♠ | 86.0% |
| 3♣ 6♣ 8♣ 8♦ 9♠ J♠ J♥ Q♥ | 9♠ J♠ J♥ Q♥ | 65.4% |
| 3♥ 3♣ 4♠ 6♠ 8♥ 9♠ J♦ K♦ | 9♠ J♦ K♦ | 59.7% |

## The overlay

![The overlay under the consumables counter: "DISCARD 8D 5S 5C 4C 2H 83.1% ±0.2"](docs/overlay.png)

Press **ctrl+opt+S** while playing. The app screenshots the game, reads the deck, your hand, the
discards left and the cards still in the draw pile, runs the solver, and shows the advice in a small
click-through panel in the game's own font:

- `DISCARD  8D 5S 5C 4C 2H   83.1% ±0.2`: discard these, draw, and scan again. The ± is the
  standard error of the estimate; with 1 discard left the answer is exact and has none.
- `PLAY  AS KS QS JS 10S   100%`: you already hold a winner.

**ctrl+opt+Q** hides the panel (the app keeps running), **ctrl+opt+R** toggles whether screen recordings (OBS) see it, and **ctrl+opt+shift+Q** quits. Click the Dock icon for Settings: hotkeys, how many discard options to list (1–3) and the time limit. Mid-round you only need to hover the deck
if you didn't follow the last discard advice: after an advised discard the app works out the pile itself. Details, options and limits: [`overlay/README.md`](overlay/README.md).

## Quick start

Requirements: macOS on Apple silicon (the overlay needs macOS 14+), Xcode command-line tools, Python 3,
and Balatro installed through Steam for the overlay.

```bash
# Solver
python3 -m venv .venv && .venv/bin/pip install numpy python-igraph
.venv/bin/python tests/test_rules.py && .venv/bin/python tests/test_symmetry.py   # builds the winning-hand tables
.venv/bin/python export_problems.py                                    # writes cache/<deck>.prob
clang -O3 -mcpu=native -Wall -Wextra -o v2 v2.c -lm

# Approximate solve of one opening, ~5 s, 3 discards (hand as a card bit mask; see decode.py)
echo 141287546224992 | COND=1 THREADS=14 RACE_BUDGET=5 RESCORE=-1 RESCORE_IN=8 RACE_SH=1 \
    ./v2 cache/Standard.prob race 3 3 8 16 0 1.5  16 8 4096 0 2  0

# Overlay
overlay/build.sh && open overlay/BalatroOverlay.app
```

The overlay asks for Screen Recording permission on first launch (it needs to screenshot the game).

## How it works

- **Rules** (`rules.py`): Balatro's hand scoring for the first blind. Every minimal set of cards that
  wins (a straight flush, a full house worth at least 300, …) is precomputed as a hypergraph
  (`hypergraph.py`): 6,841 winning sets for a standard deck.
- **Symmetry** (`symmetry.py`): suits and some ranks are interchangeable, so equivalent hands are solved
  once (144 symmetries for Standard).
- **Solver** (`v2.c`): exact probabilities from integer counting DPs over the remaining deck; exact
  2-discard solves with orbit enumeration, a certified mode with a betting-based statistical test, and
  a time-budgeted racing solver for 3–4 discards. Fork-parallel; about 5 s per hand on an M4 Pro.
- **Overlay** (`overlay/`, Swift): Vision OCR for the counters, sprite matching against the game's
  own card and deck-back images for the hand and deck, then `v2` on the result.

The full technical record (architecture, invariants, measurements, what was tried and rejected) is
[`HANDOFF.md`](HANDOFF.md). Tests: `tests/regress.sh ./v2 <outdir> && diff -r tests/golden <outdir>` (solver) and
`tests/test_rules.py`, `tests/test_symmetry.py` (rules and symmetry).

## Layout

| Path | What |
|---|---|
| `v2.c` | The solver |
| `rules.py`, `hypergraph.py`, `symmetry.py`, `export_problems.py`, `decode.py` | Rules, winning sets, symmetry groups, export to the solver's format |
| `cache/` | Precomputed problem files for each deck |
| `overlay/` | The macOS overlay app |
| `tests/` | Solver regression suite with golden outputs; Python tests of the rules and symmetry |
| `results/` | Reference solves and accuracy data |
| `experiments/combined/` | Combined-time benchmark harness (plays whole rounds following the advice) |
| `archive/` | Instrumented builds and older versions (history only) |
