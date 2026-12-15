# Balatro round-1 solver — status and findings (build steps 1–2 done, step 3 started)

> **Superseded in parts by HANDOFF.md (latest state, all measurements, failed ideas). Read that first.**

## What's here

| File | What it does |
|---|---|
| `rules.py` | Balatro hand evaluation and scoring, Plasma rule, the 5 fixed problems + Erratic(seed) |
| `hypergraph.py` | Minimal winning multisets by **brute force** over every ≤5-card multiset (ground truth, ~25 s for all five, cached) |
| `symmetry.py` | Full automorphism group via bliss (igraph), group closure, **exact Burnside orbit counts** |
| `draw_equiv.py` | Measures exact equivalence among draws at chance nodes |
| `v1.c` | First exact last-layer evaluator (independent-set counting); kept as a reference |
| `v2.c` | Solver core: rank-sweep DP, fast exact V1, racing solver for any number of discards, experiment modes |
| `test_rules.py`, `test_symmetry.py` | Threshold tests, closed-form edge counts, group/orbit tests |

Run: `python3 test_rules.py && python3 test_symmetry.py`. Requires `numpy` and `python-igraph`.

C solver: `gcc -O3 -march=native -o v2 v2.c -lm`. Problem files: `python3 export_problems.py` writes `cache/<deck>.prob`.

- `./v2 cache/Standard.prob validate 3000 8` — DP vs DFS on random keeps.
- `echo <hand mask> | COND=1 ./v2 cache/Standard.prob race 2 5 32 256 0 2 5` — solve an opening with 2 discards (config B). It prints mask, value, best keep mask, seconds.
- For 3 discards, give one block of `shortlist n0 nmax 0 z` per depth from 2 up to d, then the top-k: `race 3 5 16 64 0 2  3 8 32 0 1.5  3`.

A card mask is a bit per card, index = position in `rules.Problem.types` (sorted by rank, then suit S, H, C, D).

## Win hypergraphs (minimal edges)

| Problem | Edges | Breakdown |
|---|---|---|
| Standard / Painted | 6,841 | 3,060 straights, 1,520 flushes, 2,208 full houses, 40 straight flushes, 13 quads |
| Abandoned | 1,018 | 72 flushes, 912 full houses, 24 SF, 10 quads (no straight wins, as predicted) |
| Checkered | 4,155 (type multisets) | 3,480 flushes, 552 FH, 90 straights, 20 SF, 13 quads |
| Plasma | 17,944 | includes 36 trips, 1,692 two-pairs, 4 quads (2–5 only; 6+ quads contain a trips edge) |

Every card is in at least one edge in every fresh deck, so there are no dead cards at the opening.

## Corrections to the handoff

1. **9-9-9-3-3 scores 292, not 296.** It still loses, so no rule changes.
2. **Canonical opening counts are about 2× the |G| lower bounds.** Burnside gives the exact numbers. Many hands have non-trivial stabilisers (for example, any hand without a J or Q is fixed by J↔Q).

   | Problem | Raw | \|G\| | Handoff estimate | **Exact orbits** |
   |---|---|---|---|---|
   | Standard | 752,538,150 | 144 | ≈5.2M | **11,232,816** |
   | Painted | 15,820,024,220 | 144 | ≈110M | **194,538,058** |
   | Plasma | 752,538,150 | 24 | ≈31.4M | **32,819,436** |
   | Abandoned | 76,904,685 | 24 | ≈3.2M | **3,395,160** |
   | Checkered | 10,293,075 multisets | 12 | ≈0.86M | **1,967,231** |
3. **Afterstate caching does not share across openings.** After keeping K and discarding X, the remaining deck is full − K − X, so the afterstate is fixed by all 8 cards seen. Two different openings never reach the same afterstate, except through symmetry. Inside one tree, transpositions only appear from depth 2 on, so only when there are 3 or more discards.

## Symmetry: confirmed, and complete

bliss returns exactly S4×S3 = 144 for Standard/Painted (suits × {T,J,Q}), S4 = 24 for Plasma/Abandoned, and S2×S3 = 12 for Checkered. Erratic is trivial (seeds 1 and 2). There is no hidden symmetry. All group elements, not only the generators, are verified to map the edge family onto itself.

## Exact draw equivalence: where it exists and where it doesn't

Sampled Standard afterstates (`draw_equiv.py`) give three nested groups that act on the draws: the global stabiliser, twin classes (cards whose swap is an automorphism), and the full local automorphism group (bliss, with kept cards fixed).

- **When discards remain after the draw, there is effectively none.** Twin reduction is 1.0× and the local group is no bigger than the global stabiliser (median 1–2). The 52-card win hypergraph tells almost every card apart.
- **On the last draw it is large, but only for small draws.** m=1: ~40× (almost every card is a blank). m=2: ~40–60×. m=3: ~4–8×. m=4: ~1.1–1.3×. m=5: 1.0×. Whole 4–5-card edges (quads, flushes, straights) can fall entirely inside a big draw, so every card stays relevant.
- The twin classes capture all of the local symmetry. Running bliss per state adds nothing.

**Conclusion:** symmetry is fully used at the opening level (the orbit table above) and at small last draws. The big draws that dominate the work get almost nothing from it. The savings there must be algorithmic.

## Feasibility (the main finding)

- Standard opening with d=2: the chance layer has Σₖ C(8,k)·C(44,8−k) = **71.1M d=1 states per opening**, 61M of them from keep-3/draw-5.
- `v1.c` solves a d=1 state exactly (max over all keeps, union-bound pruning, independent-set counting) in **~0.49 s**. That works out to about a year of CPU per opening.
- So an exact full database is infeasible, even for d=2 (Round 2 below gets d=2 to ~0.5 s per opening with ~0.1 pts regret). Exact d=3/4 is infeasible even for a single opening. The plan needs to change: **solve on demand** for the hand actually dealt, and make the last-layer probability roughly 10⁴–10⁵× faster.

## Round 2: the next steps, implemented and measured (`v2.c`)

All numbers are Standard deck on this 2-core machine unless noted. "Points" means percentage points of win probability.

### Exact speedups (no accuracy loss)

| Change | Before | After | Check |
|---|---|---|---|
| Rank-sweep DP for P(K ∪ Y wins), any number of draws | 35 ms per keep (5-card draw) | 0.5 ms (70×) | Equals the old counter on 42,000 random keeps across Standard, Painted, Abandoned and Plasma (max diff 1e-16), and brute force on spot checks |
| Last layer V1: DP + junk-keep dominance + keeps tried in order of their union bound, stopping once the bound can't beat the best | 490 ms per state | 2.4 ms (~200×) | Identical V1 on 25 states vs `v1.c` |
| Hybrid counter (old DFS for draws ≤3, DP for 4–5) | | small gain | |

Junk-keep dominance is **proven** only at the last discard: a kept card that lies in no usable winning set is never better than drawing one more card (a superset coupling). At earlier discards it is still a conjecture.

Two bugs were caught by the cross-checks. Both were the ace-low straight flush (A-2-3-4-5): the DP dropped the run too early, and it dropped the "has an ace" flag too early.

Per-state V1 cost elsewhere: Abandoned 0.5 ms, Plasma 6 ms, Painted 38 ms. When win chances are high the union bound saturates and prunes little, which is why Plasma and Painted are slower.

### Approximations, with measured loss

**1. Evaluate only the top-k keeps at the last layer** (400 random states, compared with exact):

| k | Speedup | Mean loss | Exact in |
|---|---|---|---|
| 3 | 4.2× | 0.33 pts | 90% |
| 5 | 2.7× | 0.09 pts | 97% |
| 8 | 1.9× | 0.01 pts | 99% |

**2. Shortlist opening actions by a cheap score.** The best score is p0 = exact chance of winning right after this draw (0.26 ms per action). Over 9 openings, with all 218 actions × 200 shared samples:

| Shortlist size | Truly best action kept |
|---|---|
| 1 | 44% |
| 3–5 | 89% (mean regret 0.05 pts) |
| 10 | 100% |

Scores with extra look-ahead cards ranked actions *worse*. The clairvoyant bound (+5 cards) is valid (it was ≥ the value everywhere) but costs 10–600 ms per action, so it was dropped.

**3. Racing with common random numbers.** Every shortlisted action is scored on the same deck orders. Samples double each round, and an action is dropped when its paired mean difference to the leader is more than z standard errors below zero. Reference: top 10 actions × 2,000 shared samples with exact V1 (25–73 s per opening).

| Config (shortlist, samples, z, top-k at last layer) | s per opening | Mean regret | Max regret | Value error (mean, max) |
|---|---|---|---|---|
| C: 3, 16→128, 1.5, top-3 | 0.12 | 0.40 pts | 1.3 | −3.0, 7.1 |
| B: 5, 32→256, 2, top-5 | 0.47 | **0.08 pts** | 0.8 | −1.3, 3.6 |
| A: 10, 32→512, 2, top-8 | 1.64 | 0.19 pts | 1.0 | −0.3, 1.7 |
| D: 10, 64→1024, 2.5, exact | 13.2 | 0.08 pts | 0.8 | −0.4, 2.7 |
| **C + conditional sampling** | 0.17 | 0.28 pts | 1.3 | −1.0, 3.1 |
| **B + conditional sampling** | 0.48 | **0.08 pts** | 0.8 | −0.8, 2.5 |

The reference itself is noisy at about ±0.3 pts, so B and D are indistinguishable. Exact d=2 would be 71M states × 2.4 ms ≈ 2 days per opening, so B is roughly 350,000× faster.

**4. Conditional sampling (unbiased).** p0 is known exactly, so sample only the draws that don't win at once and use E = p0 + (1 − p0)·E[V | no immediate win]. This roughly halves the value error at the same time. It needs proxy_extra = 0 and is switched on with `COND=1`.

**Other decks, config B, d=2:** Plasma 0.45 s, Abandoned 0.3 s, Painted (10-card hand) 0.5–2.4 s per opening.

### Three or more discards (nested racing)

- **Fast nesting** (outer 5, 16→64 samples; inner 3, 8→32; top-3): 3–8 s per opening.
- **Heavier nesting** (8, 16→128; inner B): 8–60 s per opening, and it was *not* better. On the one opening where the two disagreed, scoring both picks on 400 shared draws (inner B) put the fast pick 2 points ahead (0.813 vs 0.793, SE 0.006 each). At this depth, noise in the outer layer dominates. Spend samples on the outer layer, not on inner precision.
- **Winner's curse:** every inner race returns the maximum of noisy means, so nested values are biased upward by ~1 point. Re-score the final choice on fresh samples if the value matters.

## Recommendations: least accuracy lost per unit of compute

1. **Always on (exact):** rank-sweep DP, junk-keep dominance at the last layer, bound-ordered keeps, conditional sampling, common random numbers. Symmetry (11.2M canonical openings) for any table.
2. **Default d=2 solver:** p0 shortlist of 5 + racing B + top-5 keeps at the last layer + conditional sampling. About 0.5 s per opening, ~0.1 pts mean regret.
3. **Shortlist size is the cheapest dial** (a shortlist of 10 never missed). Top-k keeps comes next. Make the sample count adaptive (racing) rather than fixed.
4. **d≥3:** nested racing with a small inner layer and more outer samples, 3–8 s per opening; re-score finalists with fresh samples. Next to try: cache V1 by (hand, remaining deck), since repeated positions do occur from depth 2 on.
5. **Database scope:**
   - Standard d=2 at ~0.5 s × 11.2M canonical openings ≈ 62 CPU-days, workable on a rented cluster.
   - Plasma d=2 ≈ 33M × 0.5 s ≈ 180 CPU-days.
   - Painted (194.5M openings) and every d≥3 table: solve on demand only.
6. **Not yet done:** a symmetric-suit merge inside the DP (Plasma and Painted V1 are 2.5–16× slower than Standard), a Checkered/Erratic version of the DP (duplicate cards), and a "draw profile" value function to replace inner races at d≥3.

## Open question resolved

Exactly 300 clears the blind: the game's win check is score ≥ requirement. Wikipedia's endless-mode NaN note relies on the same comparison. So 9-9-9-4-4 wins.
