# HANDOFF: Balatro round-1 solver (state as of 2026-12-15, after round 7: combined time — worker pool, control variates, adaptive stop)

Read this first. Everything here was measured; the "tried and rejected" list (section 9) is there so nothing gets re-tested. Older raw notes are in `archive/` (`HANDOFF_round4_raw.md`, `NOTES.md`). **This file supersedes them.**

---

## 0. Quick start (Apple M4 Pro, 14 cores: 10 P + 4 E, 24 GB, arm64)

```bash
cd balatro_r1
python3 -m venv .venv && .venv/bin/pip install numpy python-igraph    # once
.venv/bin/python tests/test_rules.py && .venv/bin/python tests/test_symmetry.py  # builds cache/edges_*.pkl (~20 s)
.venv/bin/python export_problems.py                                   # cache/<deck>.prob
.venv/bin/python -c "import rules,symmetry as sy
for f in (rules.standard,rules.plasma,rules.abandoned):
    p=f(); o,g=sy.automorphisms(p); el=sy.closure(g,len(p.types))
    open(f'cache/{p.name}.grp','w').write(f'{len(el)} {len(p.types)}\n'+'\n'.join(' '.join(map(str,e)) for e in el)+'\n')"
clang -O3 -mcpu=native -Wall -Wextra -o v2 v2.c -lm                  # must compile with 0 warnings
erratic/build.sh                                                      # v2e (v2.c with -DERRATIC) and erratic/mkprob
tests/regress.sh ./v2 /tmp/out && diff -r tests/golden /tmp/out      # must print nothing (~2.5 min)
```

- `.grp` files (symmetry groups) are not written by `export_problems.py`; `exactK`/`exact2` need them.
- `python3 decode.py <mask> ...` prints Standard masks as cards.
- On x86 with BMI2, `set_state` uses PEXT automatically. Timings below are all from the M4 Pro unless marked "old machine" (2-core x86, 7 GB).

---

## 1. Problem

- **Goal:** maximise P(clear the Ante-1 Small Blind with the first and only hand played), using only discards.
- **Policy shape:** play a winner as soon as you hold one; otherwise discard 1–5 cards and draw back to hand size. With no discards left and no winner, you lose.
- **Decks:** Standard (52 cards, hand 8, target 300), Painted (hand 10), Abandoned (40 cards, no J/Q/K), Checkered (26 types × 2 copies), Plasma (score ((c+m)/2)², win iff c + m ≥ 49), Erratic (random 52, duplicates).
- d = number of discards = 3 + 1 (Red deck) − 1 (Blue stake or higher), so 2–4.
- **Win = the hand contains a minimal winning set (an "edge").**

### 1.1 Verified rules (don't re-check)
- 9-9-9-3-3 scores 292 (not 296) and loses. **Exactly 300 wins** (the check is score ≥ requirement), so 9-9-9-4-4 wins. All other threshold examples in the original brief are correct.
- RULE 0 (target 300) wins: quads; FH with 3·chip(trips) + 2·chip(pair) ≥ 35; flush with top-5 chip sum ≥ 40; straights only 8–Q, 9–K, T–A (Q-high or better); any straight flush (low ones via the run, ≥ T-high ones are already flushes with sum ≥ 40); wheel SF A-2-3-4-5 suited.
- RULE 1 (Plasma): any flush, any straight (wheel included), trips with chip ≥ 6, any FH, two pair with chip sum ≥ 14 (S ≥ 27), quads.
- Chips: 2–10 face value, J/Q/K 10, A 11.

### 1.2 Win hypergraphs (brute force over all ≤ 5-card multisets, `hypergraph.py`)

| Deck | Edges | Breakdown |
|---|---|---|
| Standard / Painted | 6,841 | 3,060 straights, 1,520 flushes, 2,208 FH, 40 SF, 13 quads |
| Abandoned | 1,018 | no straight can win |
| Checkered | 4,155 (type multisets) | |
| Plasma | 17,944 | incl. 36 trips (rank ≥ 6), 1,692 two pairs (S ≥ 27), quads only for ranks 2–5 |

Every card lies in some edge of a fresh deck, so **there are no dead cards at the opening.**

### 1.3 Symmetry (bliss via igraph; complete: no hidden symmetry)

| Deck | \|G\| | Group | Exact canonical openings (Burnside) |
|---|---|---|---|
| Standard | 144 | S4 suits × S3 on {T,J,Q} | 11,232,816 |
| Painted | 144 | same | 194,538,058 |
| Plasma | 24 | suits | 32,819,436 |
| Abandoned | 24 | suits | 3,395,160 |
| Checkered | 12 | ♠↔♥ × S3 {T,J,Q} | 1,967,231 (multisets) |
| Erratic | 1 | trivial (seeds 1, 2) | |

"raw / |G|" underestimates the orbit count by ~2× (many hands have non-trivial stabilisers); always use the exact column.

---

## 2. Files

| Path | What |
|---|---|
| `rules.py` | Balatro evaluation, `Problem` definitions, `erratic(seed)`. Ground truth for all rules. Types sorted by (rank 2..14, suit S, H, C, D). |
| `hypergraph.py` | Brute-force minimal edges, cached in `cache/edges_<name>.pkl`. |
| `symmetry.py` | Automorphisms (bliss), group closure, Burnside counts. |
| `export_problems.py` | Writes `cache/<deck>.prob` for C, plus `cache/Checkered.prob` and `Checkered.grp` (physical cards, section 2.1). |
| `decode.py` | Standard mask → cards. |
| **`v2.c`** | **The solver** (~1,750 lines, single file, global state, fork-based parallelism). Section 3. |
| `experiments/combined/` | Combined-time harness (round 7, section 13): `sim.py` plays seeded rounds, `bench.py` gen/run/eval/report. |
| `tests/` | `regress.sh` + `golden/`: regression suite of the C solver (section 5). `test_rules.py`, `test_symmetry.py`: threshold tests, closed-form edge counts, group orders, orbit counts (run as scripts, or with pytest). |
| `archive/round4d/` | Round-4d instrumented copy `v2_exp.c` (dumps, node census, phase timers), `canon8.py`, category-8 dump (B1 input in `RESEARCH_4d.md`). **Not** the solver. |
| `overlay/` | macOS hotkey + screenshot + click-through overlay front end (Swift, `overlay/build.sh`). Reads deck, hand, discards and the draw pile from a screenshot, runs `v2 race` on it (`RACE_R=1`, `RACE_TOPN=3`) and shows the top 3 discards (or the winning play) with P(win) ± SE. Screenshot reading takes ~0.23 s warm (OCR 0.09, hand 0.08, deck 0.035, table 0.03; Apple M-series). See `overlay/README.md`. Not part of the regression suite. |
| `RESEARCH_4d.md` | Research and experiment plan for the next speedups (section 10). |
| `results/` | Current reference data (section 8); `results/history/` holds superseded runs. |
| `archive/` | Old sources and notes: `v1.c` (first exact last-layer solver, independent-set DFS, ground truth), `v2_round2.c`, `v2_round3_pre_mac.c`, `v2_round4_cert{1,2,3}.c`, `v2_round4_pre_dp1.c`, **`v2_round4_pre_refactor.c`** (last version with all removed modes), `draw_equiv.py`, `NOTES.md`, the old handoff. |

### 2.1 Data conventions
- **Card mask:** u64, bit i = type index i in `rules.Problem.types`. Standard: i = 4·(rank − 2) + suit, suits S, H, C, D. **Abandoned has 40 types (2–10, A), so its indices differ; never decode Abandoned masks with Standard indexing** (that once produced a false "bug").
- `.prob`: line 1 `n_types n_edges rule` (rule 0 = target 300, 1 = Plasma, **2 = Checkered**: target 300 with flush groups); then `rank suit chips` per type; then one edge mask per line.
- `.grp`: line 1 `n_elems n_types`; then one permutation per line (image of each type index).
- **Painted** = `Standard.prob` with 10-card hands; hand size is always `popcount(H)`.
- **Checkered** (`cache/Checkered.prob`, `.grp`, written by `export_problems.py`) = 52 *physical* cards in Standard layout: copy c of (rank r, suit s ∈ {♠, ♥}) is bit 4(r − 2) + s + 2c. So the second copies sit in the C/D slots, `decode.py` prints them as ♣/♦, and the flush groups are {0, 2} and {1, 3}. Edges are the 4,155 type-multiset edges expanded to 47,873 physical edges (checked against `rules.py` on 20,000 random hands: 0 mismatches). Duplicates can't form a flush house or five of a kind (only 2 copies per suit), so the win rule is Standard's with merged suits.
- `.grp` for Checkered: the 12-element type group lifted, × the global copy swap per suit = 48 elements. The 2²⁶ per-rank copy swaps aren't listed; the solver handles them analytically (3.8).
- **Erratic is a separate binary, `v2e`** (round 8, section 15): `v2.c` compiled with `-DERRATIC` plus `erratic/kernels.h`; the normal `v2` build compiles none of it (its machine code is byte-identical with and without the Erratic code). Problems come from `erratic/mkprob` per deck or pile.

---

## 3. `v2.c` architecture and invariants

**Exactness invariant used everywhere:** every DP value is an integer count of card subsets until the final division by C(n, m). The maximum is 5.7·10⁵ in exhaustive mode and ≤ C(47,10) ≈ 5.2·10⁹ for any see-ahead call, far below 2⁵³. So all additions are exact and **results do not depend on summation order** (reordering, memoising or vectorising is bit-exact). The F tables in `set_state` are integer counts too.

### 3.1 `P_dp(K, m)`: generic rank-sweep DP
P(K ∪ Y contains an edge), Y a uniform m-subset of the global deck `Rm` (`Ncur` = |Rm|). Sweep ranks A → 2. State `St`: `drawn`; `grun` (straight run); `anyA` (Plasma wheel); `bt`, `bp` (best trips/pair chip so far); per suit `cnt` (0..5, 5 = resolved, not winning), `sum` (top-k chip sum; **63 = "will reach 40 for sure"**), `run` (SF run, ranks ≤ 9 only), `hA` (suit holds the ace, for the wheel SF). Packed into a u128 hash key; two hash tables, capacity by m (≤5: 2¹⁴, ≤7: 2¹⁸, else 2²¹).
- **Exact collapses after each rank:**
  - a suit that can't reach 5 cards → `cnt = 5`
  - flush: if sum + need·(next chip) < 40 → dead; if sum + need·2 ≥ 40 → `sum = 63`
  - `hA` cleared once the wheel is unreachable (r > 5 needs fut ≥ 4; r ≤ 5 needs run ≥ 6 − r and fut ≥ r − 2)
  - `run` cleared once run + fut < (hA ? 4 : 5)
  - `grun` zeroed after rank 8 (RULE 0)
  - `bp` zeroed if 3·(next chip) + 2·bp < 35, and `bt` zeroed if 3·bt + 2·(next chip) < 35
  - states that can't still draw m cards are dropped

  A winning path adds w·C(cards below r, m − drawn) and stops.
- **Flush groups:** all flush logic counts cards per group `GM[g]` (a suit mask): one group per suit, except Checkered ({0,2}, {1,3}; up to 2 cards of a group per rank). `SMASK[g]` is the group's card mask.
- **`CAT` bits:** 0–3 flush/SF in group g; 4 rank hands (FH, quads, Plasma trips and two pair); 5 straights; **bit 6 = test flag that disables shortcuts**. Explicit suits are enumerated card by card. Other suits are counted per rank if bit 4 or 5 is on, otherwise lumped into one blank pool. **With several categories, `P_dp` returns the union, not the intersection.**
- Used for: final hands of ≥ 10 cards (Painted, via `P_ie`); the see-ahead bound `P_dp(K, m+5)`; p0 (P(win right after the draw)) for action ordering; and as the reference in the checks.

### 3.2 `P_dp1(K, m)`: the same DP for ≤ 1 explicitly tracked suit
Identical transitions, written once in `dp1_step` (always inlined). The state is packed into 29 bits (`drawn 4 | grun 3 | anyA 1 | bt 4 | bp 4 | cnt 3 | sum 6 | run 3 | hA 1`), stored in a generation-stamped open-addressing table (no clearing). Every cached category uses it. `NODP1=1` falls back to `P_dp`. Checked by `dp1check` (0 difference).

**Suffix memo (`sufW`, env `SUFCUT`, default 8, 0 = off, max 9).** For categories that track ranks (4, 5, 6, 8+s), Rall is rank-local. The forward sweep runs A → cut+1. Each state entering rank `cut` then adds w·W(cut, state, left), where W = the number of winning ways to draw `left` more cards from ranks ≤ cut. W is computed top-down with memoisation at every rank ≤ cut. Its key is the state (drawn replaced by left), the rank, flags (useRank, useStr, tracked group?, RULE), and the descriptor of ranks 2..r: 10 bits per rank (kept, kept in group, group deck, other deck), **u128** (a u64 overflowed at cut 8 and gave wrong values; see 10). The memo is global per process: 2²⁰ slots (25 MB), flushed at 70% load. 2²²–2²⁴ were no faster, and the bigger tables cost page faults in short-lived fork workers (Abandoned got 35% slower at 2²²). Integer counts, so it's bit-identical to the plain sweep (`dp1check` with SUFCUT 0, 7, 9; all exact solves unchanged).

### 3.3 `P_ie(K, m)`: exact inclusion–exclusion
With ≤ 9 final cards, two groups can't both hold 5 cards, so the flush events F_s are disjoint. With U = rank hands ∪ straights:
**P(win) = P(U) + Σ_s [P(F_s ∪ U) − P(U)]**, summed only over groups that can still reach 5.
- **10–14 final cards (Painted):** two flushes can coexist, never three. For each pair a < b of groups that can both reach 5 with the m draws (~3% of calls), subtract P(F_a ∩ F_b ∖ U).
- **RULE 0, |K| + m = 10:** that pair forces K ⊆ a ∪ b and every draw into a ∪ b, so no rank holds 3 cards and U reduces to the straights 8–Q, 9–K, T–A. `pair_direct` counts it exactly: it enumerates the a-side and b-side draws, buckets each by its rank pattern on 8..A (128 classes), and combines them (the `FOK` table: 5-card flush with chip sum ≥ 40 or a straight flush, wheel included).
- **Otherwise** it uses P(F_a ∪ U) + P(F_b ∪ U) − P(U) − P(F_a ∪ F_b ∪ U), with the last term a 2-group `P_dp` memoised by `catP2`.
- **≥ 15 cards:** `P_dp` with CAT = 0x3f.

Values come from sums of quotients, so they can differ from `P_dp` in the last ulp. That is why Painted `validate` now reports 2.22e-16 (it was 1.11e-16 when Painted used `P_dp`).

### 3.4 `catP(K, m, which)`: global memo (2²¹ slots, flushed at 70% load)
The key holds exactly what the value depends on. Per-(K, deck) profiles are cached across consecutive calls. They are built from one 4-bit nibble per rank (`RSH[r]`, `NIB` = every deck file has that layout, checked at load; the old 13 × 4 loop remains as a fallback): ~5% faster on both test actions.

| which | Term | Key |
|---|---|---|
| 0–3 | flush/SF of suit s | (kept ranks in s, deck ranks in s, m, #other deck cards); suit index not in key |
| 4 | rank hands | per-rank (kept, deck) counts, m |
| 5 | straights | per-rank (kept?, deck count), m |
| 6 | U | per-rank counts, m |
| 8+s | F_s ∪ U | suit-s masks + per-rank counts, m (suit index not in key) |
| (catP2) | F_a ∪ F_b ∪ U | both groups' masks (sorted) + per-rank other-suit (kept, deck), m |

Checkered keys use 2 bits per rank for the group's kept/deck counts, plus per-rank other-group (kept, deck) counts for 8+s.

`catUB(K, m, stop)` = Σ of category terms, an exact upper bound with early stop. `CATPROF=1` (with `exactK`) prints calls, misses and DP time per category.

### 3.5 `P_dfs(K, m)` and `P_exact`
Independent-set counting over the relevant edges from `set_state`. `P_exact` uses `P_dfs` for m ≤ `DFS_MAX_M`, else `P_ie`. **`DFS_MAX_M = 3` in `race`, 0 in exact modes and (round 6) in CERT bet samples** (`exactK`/`exact2`; env `DFSMAX` overrides). This is measured: 20.2 → 12.7 s on the old machine.

### 3.6 `set_state(H, R)` and `set_state_inc`
`set_state` scans the edge list `EL`/`NEL` and builds, by subset-sum (zeta) transforms over the hand's local bit positions:
- `F[kl][j]` = # edges with hand part ⊆ kl and deck part of size j
- `U[m][kl]` = union of hand parts usable with m draws

It returns 1 if H already wins. Local masks come from PEXT (x86 BMI2) or byte lookup tables (arm64).

`set_state_inc` is used only inside `exact_chance_part` when `DFS_MAX_M == 0`:
- Per action, a base table holds every edge's (K-part, deck size); per draw, only edges touching the drawn cards X are corrected.
- **Aggregated corrections:** an edge with exactly one drawn card x moves (K-part, j) → (K-part + x, j − 1). `ctxD[x]` holds these moves summed per (K-local mask, j), so a draw applies ≤ 2^|K|·5 entries per card instead of every edge containing x. Then every edge with ≥ 2 drawn cards is fixed once, at its two lowest drawn cards, from the per-pair lists `ctxPair`: undo its single-card moves, apply the true move. `ctxWin1[x]` flags a one-card win.
- Checked by a scratch build that compared F with a from-scratch `set_state` on every draw of three actions (Standard, Painted, Checkered): F bitwise equal, U always a superset.
- F stays exact. U keeps stale contributions (a superset), which only weakens the junk filter, so V1 stays exact.
- It does not build the `rel*` lists, so `P_dfs` can't be used there.

### 3.7 `V1(H, R, &bestK)`: exact value with one discard left
1. Enumerate keeps with |K| from hs − 5 to hs − 1.
2. **Junk-keep dominance** (proven at the last discard only): skip a keep holding a card in no usable edge if that card could be dropped (`kl & ~U[m][kl]`).
3. Union bound per keep from F. Visit keeps in bound order via a max-heap: O(n) build, pop on demand.
4. **Lazy re-keying (round 6, default; `LAZYV1=0` = old order):** a popped keep (m ≥ 3) that only has its F bound gets its *full* `catUB` (not the early-stopped one, which is not a bound) and goes back into the heap with that key. A keep popped with its catUB key is evaluated with `P_exact`. Stop when the top key ≤ best. Keeps are thus evaluated exactly in catUB order.
   - Measured on bench_v1: 10-card hands 1.03 → 0.77 ms/state (exact evals 22.6 → 17.3); 8-card 0.178 → 0.167 ms. Values identical.
   - It changes which keep is reported only on exact ties: 2 of the 4,000 `query4000` states, where both keeps give the bitwise-identical probability by `P_ie`, `P_dp` and `P_dfs`. The golden was regenerated for that.
5. `TOPK > 0` = approximate (only the first k keeps; uses the old order). `NOCAT=1` disables catUB.

Measured (old order): 2.8 exact keep evaluations and 13.9 catUB calls per V1 (8 cards); 22.6 and 164 for 10 cards.

### 3.8 Exact two-discard solve
- **Checkered copy swaps:** swapping the two copies of one (rank, suit) is a symmetry whenever both are in the deck. `copy_canon(X, R)` keeps only draws where a single drawn copy is the first one, weighting each by 2^k (k = such types). The stabiliser test uses `copy_canon(g(X))`, so weight = |Stab|/fix · 2^k. The orbit-weight assert still checks the total, and turning it off gave identical action values with 6.6–9.8× more orbits. Keeps are deduplicated the same way (`copy_canon(K, H)`).
- **`exact_chance(H, K, R, m, stab)`:** enumerates all m-subsets X of the deck. It keeps the canonical draw (smallest mask) of each orbit under Stab(H) ∩ Stab(K), weights it by the orbit size, and sums V1. It asserts the weights total C(n, m). It filters the edge list to edges ⊆ K ∪ R. **Forked over `THREADS` workers** (interleaved 256-draw blocks, pipes): results are bit-identical; scaling flattens past 10 workers (the P-cores).
- **`exact2` (no CERT):**
  1. Order actions by p0. The first action is solved exhaustively and becomes the incumbent.
  2. Skip actions equivalent under Stab(H) to one already handled.
  3. Prune an action if `catUB(K, m+5)` ≤ best, else if the see-ahead bound `P_dp(K, m+5)` ≤ best; otherwise solve it exhaustively.

  Verbose (`exact2 v`) logs each action's mask and value to stderr. `PROGRESS=1` prints enumeration progress.
- **`exact2_cert` (env `CERT=δ`, recommended δ = 1e-9):**
  1. Solve the top-p0 action exhaustively.
  2. **Screen all unresolved actions in parallel over actions** (fork pool, shared-memory counter). Per action: catUB(m+5) → see-ahead → **betting test**.
  3. Solve the survivor with the highest estimate exhaustively.
  4. Rescreen only if the incumbent improved.

  The chosen value is always exact; P(not optimal) ≤ (#cert-pruned)·δ.
  - **Screening costs (round 6)** go through the same fast paths as the exhaustive solve:
    - Bet samples use `set_state_inc` + `P_ie` (`BETDFS=0`, default; `BETDFS=3` = old full `set_state` + DFS). Bet CPU-s on the 9 openings fell 42 → 26, with identical outputs and sample counts.
    - The see-ahead bound uses `P_see` = `P_ie` when exact (no flush groups, < 15 final cards; `SEEIE=0` = old `P_dp`): 21.5 → 17.7 CPU-s, identical outputs. Painted (15 cards) and Checkered still use `P_dp` there.
  - **Betting test** (Waudby-Smith & Ramdas): H0: E[V1 | no immediate win] ≥ thr = (best − p0)/(1 − p0). Draws are sampled conditional on no immediate win by rejection.
  - Capital ∏(1 + λᵢ(thr − xᵢ)) with predictable λᵢ = clip(g/(σ̂² + g²), 0, 0.5/(1 − thr)), g = thr − μ̂, using a prior pseudo-observation (μ = thr, σ² = 0.25).
  - By Ville's inequality, stopping at capital ≥ 1/δ errs with probability ≤ δ at any stopping time. Phase 1 runs ≤ `BET_MAXN` = 1,024 samples on one core; `bet_deep` continues up to 131,072 in parallel batches, with λ fixed per batch (still predictable).
  - An action whose estimate is within 0.2 pts of the incumbent stops sampling and is solved exhaustively.
  - Sample i uses its own seeded stream, so results are independent of `THREADS`.

### 3.9 `race`: approximate solver for any d
p0 shortlist, then successive halving with common random numbers; an action is dropped when its paired mean difference to the leader is below −z SE. `COND=1` samples only non-winning draws and uses p0 + (1 − p0)·mean (unbiased; needs proxy_extra = 0). Recursive for d ≥ 3. `RACE_DUMP=1` prints every shortlisted action at the top level.

Round 6 additions (all outputs unchanged unless the new env knobs are set):
- **Parallel top level:** the samples of each halving round (and of the re-score) are spread over `THREADS` fork workers. Every sample has its own seeded stream, so results don't depend on `THREADS`. Measured: 4–4.6× on 14 workers at d = 3.
- **Shortlist proxy:**
  - p0 comes from `P_see` (cached `P_ie` when exact) instead of the generic `P_dp`: 20.0 → 5.8 ms per race call for the proxy alone.
  - The exact top-A by p0 is found lazily (`LAZYPROXY`, default on): every keep gets the union bound from one `set_state`, and exact p0 is computed only while the bound can still enter the shortlist. Race call 23.9 → 17.8 ms (Standard), 8.0 → 6.1 (Abandoned), 52 → 43 (Checkered). Results identical.
- **Re-score (`RESCORE=n` top level, `RESCORE_IN=n` inner levels):** the chosen action is re-valued on n fresh draws (seed independent of the selection). This removes the winner's-curse bias of the in-sample mean, which was 0.4–0.9 pts at d = 3. With both set, the reported value is an unbiased estimate of the value of the policy actually played (racing at every level), so in expectation it is a **lower bound** on the optimum. The output gains `se <SE> raw <in-sample mean> nrs <re-score samples>`.
- **Time budget (`RACE_BUDGET=T` seconds, with `RESCORE=-1`):** the top level stops doubling once the next round would pass `RACE_FRAC`·T (default 0.7). The rest of T re-scores the chosen action in parallel batches. Racing that ends early (one survivor) leaves more for the re-score. Only the first round can't be cut, so d = 4 on Painted/Checkered runs 5.3–7.7 s for T = 5. `SEED` sets the seed (default 4242).
- **`evalK` mode** (race args; stdin `H K1 K2 …`): values each keep under the race policy below it on the same `NEVAL` fresh draws (paired), with the difference to K1 and its SE. Used for the accuracy table (7.4). (Bug fixed: the serial path computed K2's p0 against a leftover sub-deck; thread-independent now. All reported numbers used 14 threads and were unaffected.)
- **Sequential Halving (`RACE_SH=1`, needs `RACE_BUDGET`)** at the top level (Karnin, Koren & Somekh 2013): ⌈log₂A⌉ rounds of equal time; survivors share sample indices (common random numbers), and the better half by mean goes on. With shortlist 16 it beats the z-elimination race at 5 s (7.4).
- **Leaf contexts (`RACE_INC`, default on):** every d = 2 race action gets the `set_state_inc` context of CERT's bet samples (edges narrowed to K ∪ R, `P_ie`). Race d = 3: 2.14 → 1.77 s, identical output.
- **Dynamic work handout:** workers take contiguous chunks from a shared counter instead of i mod THREADS, so E-core workers no longer hold up each round. −6.9% at d = 3 on 14 workers, identical output. (The static assignment and its `RACE_DYN` switch were removed in the round-7 cleanup.)
- **Top-level shortlist for d ≥ 3 by P(K, m + 5) (`RACE_PROXY_TOP`, default 5; 0 = p0)**, computed in parallel. For d = 2, p0 stays (it ranks best there, 7.2). The shortlisted keeps keep exact p0 for `COND`. The budget clock now starts before the shortlist. It fixed the one large miss at 5 s (opening 361616245760: +1.18 pts at d = 3, +0.95 at d = 4); the other openings gave the same pick or a −0.09 to 0 pt tie. This intentionally changed `race_d3` in the golden set (opening 2's pick).

### 3.10 What the refactor removed (all recoverable from `archive/v2_round4_pre_refactor.c`)
| Removed | Why |
|---|---|
| `Vd`, `chance`, mode `solve` | old generic d-discard solver; superseded by `exact2` and `race` |
| `ub_suit`, `ub_U`, `action_ub`, mode `ubK` | failed category-split bound (9.4) |
| empirical-Bernstein CERT (`cert_part`, `cert_batch`, `cert_prune`, `cert_look`, `cert_deep`), `CERT_EB`, `CERT_OLD` | replaced by the betting test (7× fewer samples) |
| env `NOSEE` | experiment knob; skipping the see-ahead bound gained nothing |
| modes `actions`, `evalK`, `finddiff`, `pk2`, `iecheck`, `time_p`, `time_ub` | one-off experiments/debug; their data is in `results/history/` |
| unused globals `Hm`, `trank`/`tsuit`, `dp_calls`, `USE_IE` | never read |

Also fixed:
- `%lu` → `PRIu64`/`SCNu64` (it now compiles with zero warnings under `-Wall -Wextra`)
- `exact2` printed the previous opening's counters for an opening that already wins (counters now reset first)

All golden outputs are otherwise byte-identical, and ASan + UBSan are clean.

---

## 4. Command reference (`./v2 <deck.prob> <mode> ...`; `./v2` alone prints usage)

| Mode | Arguments | Output |
|---|---|---|
| `validate` | `n hand` | DP vs DFS vs P_ie on random keeps; aborts on mismatch |
| `catcheck` | `n` | fast category DPs vs the same categories with shortcuts off (bit 6) |
| `dp1check` | `n` | `P_dp1` vs generic `P_dp` (shortcuts off), 11 category masks, m = 1–10, 8/10-card hands |
| `query` | `[topk]`, stdin `H R` lines | exact V1 value and best keep |
| `bench_v1` | `n hand removed [topk] [dfsmax]` | V1 values on random states (stdout), stats (stderr) |
| `exactK` | `H K` | exact 2-discard value of one action (needs `.grp`) |
| `exact2` | `[v]`, stdin opening masks | exact 2-discard value; with `CERT=δ`, the certified pipeline |
| `race` | `d`, then per depth 2..d `shortlist n0 nmax proxy_extra z`, then `v1topk`; stdin openings | `H value K seconds samples V1calls` (+ `se raw nrs` with `RESCORE`) |
| `evalK` | as `race`; stdin `H K1 K2 …` | paired values of the keeps under the race policy (`NEVAL` draws, `SEED`) |
| `vsample` | `H K n` | `X win V1` for n uniform draws (stratification data) |
| `cvcheck` | `n` | exact count control `cv_count` (m′ = 1, 2) vs `P_see` on n random states; exits 1 on a mismatch |

**Environment (round 7, section 13):** `RACE_POOL` (persistent worker pool, default 1), `RACE_CV=1` (control variates at the top level), `RACE_CVM` (control horizon m′; default 2 at d = 2, 3 above), `RACE_ADAPT` (1 = z/ε stop, 2 = expected-opportunity-cost stop), `ADAPT_Z` (2.5), `ADAPT_EPS` (0.001), `ADAPT_EOC` (0.0003), `ADAPT_MIN` (16). `evalK` also takes `RACE_R=1` (`H R K1 K2 …`) and `RACE_CV`.

**Environment:** `RACE_R` (`race` reads `H R` pairs instead of openings, for any draw pile; used by `overlay/`), `RACE_TOPN` (with `RACE_SH` + `RESCORE=-1`: halve down to n keeps, re-score all n on shared fresh draws, print a second line `top K v se ...` best first; used by `overlay/` with n = 3; off by default, golden output unchanged), `THREADS` (worker processes, default 1, max 64), `CERT`, `BET_MAXN`, `COND`, `RACE_DUMP`, `PROGRESS`, `DFSMAX`, `NOCAT`, `CATPROF`, `NODP1`, `LAZYV1`, `BETDFS`, `SEEIE`, `RACE_BUDGET`, `RACE_FRAC`, `RESCORE`, `RESCORE_IN`, `SEED`, `NEVAL` (2 … 65,536), `LAZYPROXY`, `RACEPROXY_DP`, `RACE_INC`, `RACE_PROXY_TOP`, `SUFCUT` (suffix-memo cut rank, default 8, 0 = off), `NOINC` (disable `set_state_inc`).

**Recommended runs:**
- Exact-in-practice, 2 discards: `CERT=1e-9 THREADS=14 ./v2 cache/Standard.prob exact2 < openings`
- Fully exact: `THREADS=14 ./v2 cache/Standard.prob exact2 v < openings`
- Approximate, 2 discards (config B + COND): `COND=1 ./v2 cache/Standard.prob race 2 5 32 256 0 2 5`
- Approximate, 3 discards (fast config): `./v2 cache/Standard.prob race 3 5 16 64 0 2  3 8 32 0 1.5  3`
- **Recommended interactive setting (round 7, section 13; what `overlay/` runs):** `COND=1 THREADS=14 RACE_BUDGET=5 RESCORE=-1 RESCORE_IN=4 RACE_SH=1 RACE_CV=1 RACE_ADAPT=1`, levels d = 2 `16 16 4096 0 2`, d = 3 `3 4 8 0 1.5  16 8 4096 0 2`, d = 4 `3 4 8 0 1.5  2 4 8 0 1.5  16 4 4096 0 2`, leaf 0. The budget is a cap; solves usually stop at 0.1–1.5 s (d ≤ 3).
- **~5 s per opening, any deck, with an unbiased value and SE** (round 6; accuracy in 7.4; superseded by the line above). Prefix every line with `COND=1 THREADS=14 RACE_BUDGET=5 RESCORE=-1 RESCORE_IN=8`:
  - Add `RACE_SH=1` as well.
  - d = 2: `./v2 cache/<Deck>.prob race 2 16 16 4096 0 2 0`
  - d = 3: `./v2 cache/<Deck>.prob race 3 3 8 16 0 1.5  16 8 4096 0 2  0`
  - d = 4 (Standard): `./v2 cache/Standard.prob race 4 3 8 16 0 1.5  2 4 8 0 1.5  16 4 4096 0 2  0`
  - The last number (leaf `v1topk`) is 0 = exact leaves. Measured paired against top-3 leaves: +1.17 pts at d = 3 and +0.68 pts at d = 4 (positive on all 9 openings), for 1.26× / 1.21× the time per sample.
  - Painted uses `cache/Standard.prob` with 10-card openings.

---

## 5. Validation (run after ANY change to `v2.c`)

`tests/regress.sh ./v2 <outdir>` then `diff -r tests/golden <outdir>` must be empty (~5 min on 14 cores). It covers:
- `validate`, `catcheck` and `dp1check` on Standard, Abandoned, Plasma and Checkered; Painted `validate`
- the V1 regression on 4,000 states (values and keeps)
- `bench_v1` values
- `exactK` (THREADS = 1 and 14)
- fully exact `exact2` on opening B with its per-action log
- CERT on the 9 openings plus one Abandoned, one Plasma, one Painted (283794796708384) and one Checkered (565428150616256) opening
- `race` at d = 2 (9 openings) and d = 3 (2 openings)
- round 7: `cvcheck` (Standard, Checkered); `race` d = 2 with control variates through the worker pool, and the same with per-batch forks (`RACE_POOL=0`; the script warns if the two differ); `evalK` with control variates
- `vsample`

The Python side has its own tests: `tests/test_rules.py` and `tests/test_symmetry.py` (run them after changing `rules.py`, `hypergraph.py` or `symmetry.py`).

Timings are stripped; everything else is deterministic (checked by running it twice).

Also:
- Build with `-Wall -Wextra` (0 warnings).
- After memory-touching changes, run an ASan/UBSan build: `clang -O1 -g -fsanitize=address,undefined`.
- After changing hand-evaluation semantics, cross-check against `rules.py`.
- A change that intentionally alters outputs must say why, and regenerate the golden set with `tests/regress.sh ./v2 tests/golden`.

Totals validated so far:
- DP = DFS on ~60,000 random keeps (all four decks), plus 30,000 Painted 10-card keeps with the new `P_ie` (≥ 223 pair corrections each run) and 3,000 Checkered keeps
- `dp1check` 0 difference on 99,000 tests, plus Checkered and suffix-memo cuts 0/7/8/9
- `set_state_inc` F bitwise equal to `set_state` on every draw of three actions (round 5)
- V1 bit-identical on 4,000 states since round 2
- `v1.c` matched brute force on 12 hand-checked keeps

---

## 6. Performance (M4 Pro unless noted; round 5, `v2.c` md5 e194132a…)

| Quantity | Now | History |
|---|---|---|
| Test action `exactK 141287546224992 141287546159104` (keep 4/draw 4, 98,591 orbits), 1 thread | **1.8 s** | 2.7–2.9 s (round 4); old machine 11.7 s; Mac start of round 4: 7.0 s |
| Opening A keep-3 winner (745,888 orbits), 14 workers | **2.0 s** | 3.1 s; 6.5 s |
| Fully exact opening A, 14 workers | **103 s** | 153 s; 313 s; old machine > 20 min, never finished |
| CERT, 9 Standard openings (mean per opening) | **2.59 s** | 3.27 s; 12.1 → 5.6 s |
| V1 on a random state (5 removed), old machine | 0.52–0.56 ms | 490 ms in round 1 |
| race fast config, d = 3, 9 openings, 1 thread | **1.42 s/opening** | 1.47 s (round 4, M4); old machine 3–8 s |

**Round-5 gains on the test action** (each measured as a back-to-back pair on the same machine): the original 2.8 s → suffix memo 2.5 s (category 8: 1.21 → 0.84 s) → aggregated `set_state_inc` 2.0 s → `dp1_step` always-inline 1.9 s → memo table 2²⁰ 1.8 s. The Checkered generalisation cost ~0.15 s until the group counts in `catUB`/`P_ie` were switched to `SMASK` popcounts. After all of it, `set_state` (inc + zeta) is ~33% of samples, then `dp1_step`, `sufW`, V1 and `catP`.

`P_dp1` is **compute/branch-bound, not memory-bound**: layers hold ≤ 290 states (98% < 64), table size 2¹⁰–2¹⁴ changes time < 8%, ~25 ns ≈ 110 cycles per state expansion. Hardware counters were not available (no Xcode/Instruments, no root).

**3 and 4 discards (race) spend their time differently** (1 thread, Standard, round 6 before leaf contexts):
- V1 at the leaves ~81%: exact keep probabilities ~50%, `set_state` ~19%, catUB ~8%. Calls cost ~100–150 µs.
- Inner shortlist proxies ~15%; the top shortlist and everything else ~3%.
- So leaf V1 speed, sample allocation and the shortlist decide 3/4-discard quality; CERT's screening/winner split doesn't apply.

**CERT time split** (9 openings, round 4; proportions roughly hold): winner exhaustive 54%, non-winner exhaustive 25% (mostly the first-by-p0 incumbent, gap 1.1–1.75 pts, plus near-ties 0.26–0.65 pts), screening 21% (of which sampling ~10%).

**Per-deck speed, 2 discards** (M4 Pro, 14 workers, CERT δ = 1e-9). Random openings from `random.Random(2026)`: 9 Abandoned 8-card, 6 Painted 10-card (2 of them already win; the 4 others timed), 9 Checkered physical 8-card non-winning. Standard uses `openings9.txt`. Every value and keep was identical in every version.

| Deck | Round 4 | **Round 5** | race d = 2 (B+COND, 1 thr) | race d = 3 (fast config, 1 thr) |
|---|---|---|---|---|
| Standard | mean 3.3 s (0.5–5.8) | **2.6 s** (0.5–4.7) | 0.089 s | 1.42 s measured |
| Abandoned | 0.39 s (0.33 in an earlier run; noise) | **0.39 s** (fork/screening bound, unchanged) | 0.024 s | ~0.4 s (est.) |
| Painted | **mean 250 s** (48–405) | **28 s** (5.6–56), 9× | 0.19–0.55 s | ~5–9 s (est.) |
| Checkered | not supported | **3.1 s** (1.9–5.6) | 0.19 s | 0.56 s (3 openings, measured) |

- **Painted, step by step** (same 4 openings): cached `P_ie` with a `P_dp` fallback for possible double flushes, 100 s; pairwise correction with a 2-group `P_dp`, 82 s; `pair_direct` count, 40 s; suffix memo + aggregated corrections, 28 s. Its single-thread profile was 97% `P_dp` before. Only 3.1% of its 10-card evaluations (22.5k of 716k) can hold two flushes.
- Painted's biggest action is keep 3 / draw 7 (~27M raw draws, |Stab| = 1). Most of the remaining time is that exhaustive enumeration, with category 8 at ~50% of it.
- **Checkered** values are 0.91–0.999: flushes are much easier with 26 cards per suit. Copy canonicalisation cuts orbits 6.6–9.8× per action.
- **Exact d = 3 is out of reach by ~10⁵×, independent of kernel speedups.** One first action needs an exact d = 2 value for each of ~10⁵–10⁶ draw orbits (stabilisers are ~trivial after a discard, 7.3), at ≥ 2.6 s each (CERT) or ~100 s (fully exact). That is ≥ 3 days per action on 14 cores. d = 3 stays approximate (race), or would need certified sampling at the top layer.

**Database scope:** at ~2.6 s/opening, all 11.2M canonical Standard openings would take ≈ 340 days on this machine, so solve on demand only. Plasma (32.8M openings) and Painted (194.5M) likewise; d ≥ 3 is approximate only (race).

---

## 7. Measured facts (don't re-measure)

### 7.1 Exact results, Standard, 2 discards (`results/exact2_*`, `results/cert7_*`)
| Opening | Exact V | Best keep | p0 rank of best | Fully exact (14 thr, before DP work) | CERT now |
|---|---|---|---|---|---|
| A 3H 3C 4S 6S 8H 9S JD KD (141287546224992) | 0.597131333 | 9S JD KD | 1 | 313 s | 3.5 s |
| 2H 3C 6H 7D 8H 8D JD QS (1649443733570) | 0.596439662 | 8D JD QS | 3 | 462 s | 6.0 s |
| B 6S 8H TC TD JS QD KS KH (61692943859712) | 0.860107617 | TD JS QD KS | 1 | 7 s | 0.5 s |
| 2D 3H 5D JD QS QC QD KS (32435593052200) | 0.866792498 | JD QS QC QD | 1 | 10 s | 0.7 s |
| 3C 6C 8C 8D 9S JS JH QH (2405651710016) | 0.654047088 | 9S JS JH QH | **13** | 336 s | 5.8 s |
| 3S 6S 9S 9H JH JC QH KD (143349633843216) | 0.767441843 | 9H JH QH | 2 | 124 s | 3.3 s |
| 2S 4C 6D 7H QC KD AS AH (989560467620865) | 0.565274613 | 7H AS AH | 2 | 382 s | 3.9 s |
| 3C 5H 6S 6H 7S QC AH AC (1693247908028480) | 0.622682046 | QC AH AC | 6 | 261 s | 3.1 s |
| 4C 6H 8H 9S 9H TC JS JC (361616245760) | 0.655750157 | 9S 9H TC JS JC | 6 | 351 s | 2.6 s |

- **CERT reproduced every exact answer** (same keep, same value) in every version.
- 922 certified bounds were checked against exact per-action values: 0 violations, minimum slack 0.32 pts (EB version, `results/history/cert2_*`).

**Other decks (CERT, δ = 1e-9):**
- Abandoned 143949578432: V = 0.482968570
- Plasma, all opening-level values ~0.94–0.98 (2216237728344 → 0.944498; 141876535340 → 0.948131; 103280574520 → 0.970318369; 704993111851144 → 0.977952; 34460680460 → 0.966541; 8916352633472 already wins). Only the Abandoned and 103280574520 runs are stored (in `tests/golden/`); the others were console runs
- On Plasma the see-ahead bound never prunes (values too high); everything goes to certification.

### 7.2 Screening proxy and racing accuracy, measured against the exact values
- **p0** (exact P(win right after the draw), ~0.3 ms) is the best cheap proxy, but weaker than first thought: the exact optimum ranks 1, 3, 1, 1, **13**, 2, 2, 6, 6. **A shortlist of 10 misses 1 of 9; a shortlist of 5 misses 3 of 9.** p(m+1), p(m+3) and p(m+5) rank actions worse.
- **True regret** (pts; `results/analyze_race_exact.py`):

  | Config (shortlist, samples, z, top-k) | Mean regret | Max regret | Optimal |
  |---|---|---|---|
  | C: 3, 16→128, 1.5, top-3 | 0.48 | 1.55 | 4/9 |
  | C + COND | 0.30 | 1.48 | 5/9 |
  | **B / B + COND: 5, 32→256, 2, top-5** | **0.24** | 1.48 | 5/9 |
  | A: 10, 32→512, 2, top-8 | 0.38 | 1.48 | 4/9 |
  | D: 10, 64→1024, 2.5, exact | 0.24 | 1.48 | 5/9 |
  | 2,000-sample top-10 reference | 0.08 | 0.40 | 6/9 |

  Every config's 1.48-pt miss is on `3C 5H 6S 6H 7S QC AH AC` (it picks 6S 6H AH AC, 0.6079). Earlier regret figures (B 0.08 pts) were measured against the noisy reference and are ~3× optimistic. The sampled reference was biased up to ~0.7 pts; **use exact values as the reference.**
- **Top-k keeps at the last layer** (400 states, old V1): k = 3 → 0.33 pts mean loss; k = 5 → 0.09; k = 8 → 0.01.
- **3 discards (nested racing):** heavier inner layers were not better. On the one disagreement, the fast pick scored 0.813 vs 0.793 (SE 0.006). Spend samples on the outer layer. Nested values run ~1 pt high (winner's curse); re-score finalists on fresh draws.

### 7.4 Accuracy of the ~5 s approximate mode (round 6, recommended runs in section 4)
14 workers, `RACE_BUDGET=5`; the machine was partly busy with other work, so the budget bought slightly fewer samples than on an idle machine.
- **Value** = re-scored on fresh draws: an unbiased estimate of the value of the policy actually played, so it errs low in expectation, never high.
- **Reference:**
  - d = 2: the exact (CERT) optimum, compared with the exact value of the chosen keep.
  - d = 3/4: a 30 s run (shortlist 16, old racing). When the picks differ, the two keeps are compared paired with `evalK` (384–1,024 shared draws; SE 0.02–0.25 pts).
  - A negative regret means the 5 s pick beat the reference.

| Deck | Discards | Openings | Time mean (max) | Value SE | Same pick as reference | Regret mean / max (pts) | Value − exact (d = 2) |
|---|---|---|---|---|---|---|---|
| Standard | 2 | 9 | 5.0 s (5.0) | 0.12 pts | 9/9 | 0.00 / 0.00 | mean −0.02, max 0.12 pts |
| Standard | 3 | 9 | 5.0 s (5.0) | 0.18 pts | 7/9 | −0.17 / 0.00 | |
| Standard | 4 | 9 | 4.9 s (5.0) | 0.26 pts | 6/9 | −0.03 / +0.44 | |
| Abandoned | 2 | 9 | 5.0 s (5.0) | 0.10 pts | 9/9 | 0.00 / 0.00 | mean +0.04, max 0.18 pts |
| Abandoned | 3 | 9 | 5.0 s (5.0) | 0.12 pts | 6/9 | −0.15 / +0.05 | |
| Checkered | 2 | 9 | 5.0 s (5.0) | 0.01 pts | 8/9 | 0.00 / 0.01 | mean +0.01, max 0.11 pts |
| Checkered | 3 | 9 | 4.8 s (5.0) | 0.01 pts | 8/9 | 0.00 / 0.00 | |
| Painted | 2 | 4 | 5.0 s (5.0) | 0.04 pts | 2/4 | 0.03 / 0.12 | mean +0.02, max 0.04 pts |
| Painted | 3 | 4 | 4.7 s (4.9) | 0.03 pts | 1/4 | 0.00 / 0.01 | |

- The Standard d = 3/4 rows are from the final code (budget-safe Sequential Halving). The rest come from the same configs one step earlier, which only overran at d = 4.
- 4 discards is measured on Standard only (the only deck where it matters).
- **Before round 6** (z-elimination race, shortlist 10/8, top-3 leaves, p0 shortlist): Standard regret max 2.31 pts at d = 3 and 1.64 at d = 4; in-sample values ran 0.4–0.9 pts high.
- **What the table does not cover:** for d ≥ 3, regret is measured against a stronger approximate run, not the true optimum. The inner levels play an approximate (racing) policy. An exact d = 3 value is out of reach (6.1), and the information-relaxation upper bound was too loose to bracket it (9.26).
- Data: `results/round5/accuracy_5s.jsonl` (the 5 s runs) and `accuracy_references.jsonl` (references, the first-pass 5 s runs and exact comparisons).

### 7.5 Win rate per deck (round 7, 3 discards, overlay setting)
100 random deals per deck (`experiments/deck_winrates.py 100 3`, data `results/decks/winrates_d3.jsonl`), each solved with the overlay's settings. Its re-scored value is an unbiased estimate of P(win) under the overlay's advice (so a slight lower bound on the optimum). SD = spread across deals; 95% CI = confidence interval of the deck's mean (t, 99 df; it includes the per-deal estimation noise). Deals that already hold a winner count as 1.

| Deck | Mean P(win) | 95% CI | SD across deals | Deals already winning | Worst deal | Median | s/deal |
|---|---|---|---|---|---|---|---|
| Standard | 86.4% | 85.0–87.9% | 7.4 | 13 | 76.7% | 84.5% | 1.5 |
| Painted (10-card hand) | 99.2% | 99.0–99.3% | 1.0 | 32 | 96.5% | 99.6% | 2.6 |
| Abandoned | 85.6% | 84.5–86.8% | 5.8 | 8 | 76.7% | 84.2% | 0.7 |
| Checkered | 99.8% | 99.7–99.8% | 0.2 | 31 | 98.8% | 99.9% | 1.2 |
| Plasma | 99.8% | 99.7–99.8% | 0.3 | 39 | 98.6% | 99.8% | 1.1 |
| Red (Standard, 4 discards) | 94.9% | 94.3–95.5% | 3.0 | 13 | 90.2% | 94.4% | 3.7 |

Red deck = Standard with 4 discards (`DECKS=Standard deck_winrates.py 100 4 … winrates_d3.jsonl`, same deals, `results/decks/winrates_d4.jsonl`): +8.5 pts over 3 discards (95% CI 7.6–9.4, paired).

**With 2 discards**, the same deals (`deck_winrates.py 100 2 … winrates_d3.jsonl`, data `results/decks/winrates_d2.jsonl`; ~0.1 s per deal):

| Deck | Mean P(win) | 95% CI | SD across deals | Worst deal | Median | s/deal | Gain from a 3rd discard (paired, same deals) |
|---|---|---|---|---|---|---|---|
| Standard | 69.5% | 66.5–72.5% | 15.2 | 48.1% | 64.8% | 0.10 | +16.9 (95% CI 15.3–18.5) pts |
| Painted | 94.6% | 93.5–95.7% | 5.4 | 80.2% | 95.7% | 0.22 | +4.5 (95% CI 3.6–5.4) pts |
| Abandoned | 66.3% | 63.6–69.0% | 13.6 | 39.5% | 62.9% | 0.07 | +19.3 (95% CI 17.7–20.9) pts |
| Checkered | 97.6% | 97.1–98.2% | 2.6 | 90.4% | 98.5% | 0.11 | +2.2 (95% CI 1.7–2.6) pts |
| Plasma | 98.2% | 97.8–98.5% | 1.9 | 93.6% | 98.4% | 0.09 | +1.6 (95% CI 1.3–1.9) pts |

Cross-check: following the advice on 160 played Standard rounds won 142 (88.8% ± 2.5), consistent with 86.4% (95% CI 85.0–87.9%). Erratic isn't supported.

### 7.3 Structure facts
- **Draw equivalence** (`archive/draw_equiv.py`):
  - when discards remain after the draw: essentially none (twin classes 1.0×, local group = global stabiliser)
  - on the last draw: m = 1 ~40×, m = 2 ~40–60×, m = 3 ~4–8×, m = 4 ~1.1–1.3×, m = 5 1.0×
  - twin classes capture all local symmetry
- **Optimal discard sizes at the last discard** (4,000 exact states): 5 → 1,548; 4 → 1,914; 3 → 178 (4.9%); 2 → 26; **1 → 0**; already winning 334. At the opening with 2 discards the best action discards 4 or 5 (all 9 openings).
- **Afterstates never repeat across openings or across keeps of one opening** (the afterstate is fixed by all cards seen). Transpositions exist only from depth 2 on, i.e. with ≥ 3 discards.
- **Stratification:**
  - Conditional V1 variance has median 0.013.
  - Variance explained (R², median/max): suit counts 0.08/0.20; rank pattern 0.17/0.60; pairs with high/low flag 0.25/0.62; suit + pairs 0.28/0.88; longest suit + pattern 0.29/0.74.
  - Data: `results/strat_samples/`, analysis `results/stratification_r2.py`.
  - CERT-pruned actions need a median of 113 samples (p90 266).
- **Category-8 key structure** (round 4d):
  - Blank-card canonicalisation is proven exact but merges only 9–10% of keys (5% of DP states).
  - **Only 29% of category-8 DP node expansions are distinct across calls**: by rank A 100%, K 91%, Q 74%, J 73%, T 53%, 9 41%, 8 27%, 7 12%, 6 6.2%, 5 2.5%, 4 0.7%, 3–2 ≈ 0.
  - Details in `RESEARCH_4d.md`.

---

## 8. Reference data (`results/`)

| File | Contents |
|---|---|
| `openings9.txt` | the 9 Standard test openings |
| `exact2_openingA_{summary,actions}.txt`, `exact2_rest7_*`, `exact2_openingB_*` | fully exact solves; the actions logs carry K mask and exact value per exhaustively solved action (B's old log has no masks) |
| `cert7_9openings_*` | round-4 CERT run (summary + verbose log) |
| `round5/accuracy_*.jsonl` | accuracy table 7.4: 5 s runs and references |
| `round5/` | round-6 CERT runs, one line per opening (`H value K time …`): `cert_standard.txt` (the 9 openings), `cert_abandoned.txt`, `cert_checkered.txt`, `cert_painted.txt`, with their `openings_*.txt` (random, `random.Random(2026)`; Checkered masks are physical cards, 2.1) |
| `exactK_race_choices.txt` | exact values of every keep the racing configs chose |
| `analyze_race_exact.py` | regret table of section 7.2 (reads `history/`) |
| `v1_states4000.txt`, `v1_states4000_exact_values.txt` | V1 regression input and values |
| `strat_samples/`, `stratification_r2.py` | stratification data and analysis |
| `history/` | superseded runs: EB-CERT runs `cert2–6`, race configs, the 2,000-sample reference, the 200-sample per-action table (`actions_9openings_200samples.txt`: `H K m p0 p+1 p+3 value t…`), the see-ahead-bound table, the partial opening-A log |

---

## 9. Tried and rejected (don't retry without new information)

**Rules and pruning**
1. "Never discard exactly 3" as a hard rule: false (optimal in 4.9% of last-discard states). Discard 1 was never optimal in 4,000 states but is unproven; branch and bound already skips such keeps for free.
2. Card swap-dominance (replace b by a, keep every edge winning): valid at every depth but almost never applies (quads/FH tie cards to ranks, flushes to suits).
3. "Junk goes first" at ≥ 2 discards: the coupling proof fails (the decks differ by one live card afterwards). Proven only at the last discard, where it's used. Using it earlier would be approximate.
4. Category-split action bound (`action_ub`): valid but looser than the see-ahead bound (0.843 vs 0.794 for an action worth 0.526); each category picks its own keep.
5. Per-draw tight bound u(X) = max_K' catUB(K'): costs about as much as exact V1.
6. Local (state-specific) automorphisms beyond the global stabiliser: none exist.
7. Afterstate caching across openings or keeps: impossible (7.3).

**Screening and sampling**

8. Look-ahead proxies p(m+1), p(m+3), p(m+5) for screening: worse than p0, and p(m+5) is ~0.1–0.6 s each.
9. Heavier inner layers for d ≥ 3: no accuracy gain. **Re-measured in round 6 without bias** (paired `evalK`, re-scored values, d = 3, 9 openings, against inner `3 8 16`): `5 8 16` +0.05 pts at 1.39× time; `3 16 32` −0.06 at 1.65×; `5 16 32` −0.02 at 2.32×; `8 16 64` −0.02 at 4.25×. The old conclusion holds.
10. Empirical-Bernstein certification (Maurer–Pontil, looks 512/2,048/8,192/32,768): valid but needs ~7× more samples than the betting test; its 7·ln(1/δ)/3n term dominates at small n. Replaced.
11. **Stratified sampling for CERT** (suit counts, rank/pair structure): ≤ ~1.4× variance cut. Exact stratum weights would be needed conditional on no immediate win, and a predictable stratum-mean control variate widens the range to [−1, 2]. Ceiling ≤ 3% of wall time. OCBA-style budget allocation has the same ceiling (it targets the same screening slice).
12. Draw-parallel sampling with a fork per small batch: fork overhead dominated. Action-parallel screening replaced it.
13. Skipping the see-ahead bound in CERT screening (`NOSEE`): no gain (it costs ~10 ms per action).

**Implementation**

14. Hybrid "DFS counter for small draws" inside exact enumeration: slower (20.2 vs 12.7 s, old machine). Keep `DFS_MAX_M = 0` in exact modes, 3 in sampling modes.
15. Hybrid counter for the racing proxy: slower (0.67 vs 0.47 s).
16. A giant fixed hash table for every DP call: cache misses. Fixed with capacity per m.
17. **Lazy best-first selection in V1** instead of sorting: slower (3.4 → 4.4 s); the loop visits many keeps. A max-heap is used.
18. Bigger/smaller DP hash tables (2¹⁰–2¹⁴ slots): < 8% effect; not memory-bound. Swiss/cuckoo/Robin Hood tables would target the wrong bottleneck.
19. Exhaustive-enumeration scaling beyond 10 workers: the E-cores add little (flattens past 10 workers = P-cores). **Not true for `race` on an idle machine** (round-7 recheck, section 13): 14 workers beat 10 by 6–18%, and 18 beat 14 by another 4–8%. (For race, the static i mod THREADS assignment made E-core workers stragglers; dynamic chunks fixed that: −6.9%, round 6.)
20. GPU batching of category DPs: rejected on paper (layers ~22 states, calls come one at a time from V1's branch and bound); see `RESEARCH_4d.md` §6.
21. A global precompiled ZDD/MDD of the win function (rejected on paper, 2026-12-14). Each query would restrict it to (K, deck) and count by cardinality, at O(|DD| · m). The per-call rank DP is already a reduced, instance-restricted MDD of ≤ 290 nodes, with pruning by draws left and chip thresholds, which a global diagram can't do. The only decision-diagram idea that pays here is cross-call node sharing, which is step 12.1 (suffix memo). Its ceiling: the DP is ~46% of Standard exhaustive time, and full reduction cuts expansions 3.4×, so ≤ 1.5× end to end.
22. **Interleaved memo slots** (key + value in one 32-byte slot, no separate used-byte array) for the `catP` table and the suffix memo: 3–4% *slower*. The 2 MB used-byte array stays in L2 and filters most probes.
23. **Blockwise (vectorisable) zeta** for F and U: no gain (1.75 vs 1.80 s on the test action). Zeta is a small share now; the int32 NEON idea isn't worth it either.
24. **Skipping the exhaustive solve of the first-by-p0 incumbent** (old next step 5): it costs only 1.5 s of 21.9 s over the 9 openings (7%) when it isn't the winner. Winner solves are 44% (unavoidable for an exact value), screening 35%, other non-winner solves 21%. Skipping would also weaken every screen.
25. **Pruning draw subtrees that already win** in `exact_chance` (counting them analytically): immediately-winning draws take only 4% of an exhaustive solve, even at p_immediate 0.80 (Painted: 0.54 of 14.6 s; Checkered 0.17 of 5.2 s).
26. **Information-relaxation upper bound** (Brown, Smith & Sun 2010; round 6). Bound = E over deck shuffles of max_K [p0(K) + 1{no immediate win}·V1(K ∪ X_K)], i.e. the clairvoyant value minus the zero-mean penalty 1{win} − p0(K). It is valid but loose: 0.72 vs exact 0.597 and 1.09 vs 0.86 at 2 discards (256 scenarios). An extra penalty λ·(1{K + next m+5 cards win} − P(K, m+5)) only loosens it (λ = 0.2 … 1.0 → 0.75 … 1.21). The max over ~200 keeps picks the luckiest; a penalty that removes that needs near-exact action values. Useless both for screening and for bracketing d ≥ 3 accuracy. (The mode is kept in the session scratchpad only.)
27. **Star1/Star2 cutoffs inside exhaustive solves** (Ballard 1983; Hauk, Buro & Schaeffer 2004–06): rejected on arithmetic. Non-winning actions that reach an exhaustive solve trail by 0.26–1.75 pts at values ~0.6. With per-draw bound 1, a cutoff only fires after a fraction 1 − gap/(1 − v) ≥ 95.6% of the draws. That saves ≤ 4.4% of their 21% share (≤ ~0.6% overall) before the cost of coordinating the fork workers. A tighter per-draw bound costs about as much as V1 (item 5).
28. **Blockwise zeta, re-timed on race d = 3** (round 6, where `set_state` is ~19%): +0.1% (1.275 vs 1.273 s, 6 interleaved reps), identical output. Still a tie.
29. **(round 7) Batch size of the top-level Sequential Halving** (`RACE_BATCH` 2/4/8/16 items per worker, with the pool): no difference beyond run-to-run noise (±5%). Fixed at 2 (`SH_BATCH`); the knob was removed. Throughput at d = 3 flattens past 10 workers anyway (E-cores).
30. **(round 7) Control variates at every level** (`RACE_CV=2`, i.e. also inside the inner races): same picks and time as top level only (aa5 vs ad5). Removed (with the fixed-β knob `RACE_CVB`). Several controls at once (m′ = 1..5 by regression): 1.86–1.92× vs 1.84× for m′ = 3 alone, not worth it.
31. **(round 7) EOC stopping** (`RACE_ADAPT=2`): ~30% less time than the z/ε rule at d = 3 but a little more regret (0.009 vs 0.000 pts/game); kept as an option, not the default.
32. **(round 7) No inner re-score** (`RESCORE_IN=0`, light inner): fastest at d = 4 (3.85 s/game, regret −0.013) but the shown % is then ~0.25 pts optimistic (inner winner's curse). `RESCORE_IN=4` keeps it honest (≤ 0) for +0.7 s/game at d = 4.
33. **(round 7) P(K, m + 5) shortlist inside inner d = 3 levels** (as the top level does): every inner race then computes the proxy for all ~219 keeps serially; a d = 4 solve got 1 sampling round in 10.6 s (vs 39 in 4.8 s). Far too expensive per sample; removed.
34. **(round 7) Multifidelity control variate with an estimated mean** (approximate control variates, Gorodetsky et al. 2020). At d ≥ 3, besides each expensive sample v (an inner race) on draw s, the cheap value L = V1(K ∪ X_s) (the same hand with one discard left) was computed on r× as many draws (r = 8 at d = 3, 32 at d = 4, by the pool); v − α(L − mean of all L) with α, β from one pooled regression, and the noise of the L means added to the stopping test. Measured first (`cvdump`): corr(v, L) 0.91 at d = 3 and 0.88–0.91 at d = 4 (a d = 2 race as L: 0.90–0.92, 20× dearer); on paired differences 3.1× (d = 3) and 5.6× (d = 4) variance cut, vs 1.6× / 2.3× for the known-mean control. L costs 0.1–0.2 ms vs 3–5 ms (d = 3) and ~60 ms (d = 4) per sample. In play (`pmf5` vs `pil5`, `results/round7/o2_*`): **slower**, 1.74 vs 1.28 s/round at d = 3 and 5.06 vs 4.97 at d = 4, same regret (−0.005 / −0.001 pts). (Rechecked on an idle machine, interleaved: still slower at d = 3, 1.44 vs 1.10 s/round, but 6% faster at d = 4, 4.57 vs 4.88, with +0.018 pts/round regret; see section 13.) At d = 3 the cheap draws add ~25% per expensive sample and the pick is usually settled early anyway; at d = 4 solves run to the cap on near-ties (rivals within ε), where a smaller SE doesn't end the race. Removed.
35. **(round 8) Interleaved suffix-memo slots, again** (key + value + generation in one 32-byte entry at 2^20 slots): 4–16% *slower*, as 22 said. What did pay was a *smaller* table and, later, a 64-bit key with 16-byte entries (the code-search winner).
36. **(round 8) Per-deck builds** (RULE, GROUPS, NGRP, NIB and GM as compile-time constants, Standard-only binary): 0.99–1.03× vs the runtime-dispatched build, i.e. nothing, once the hot loops are cloned per rule and category (section 14). Same for a per-discard-count build: every depth spends its time in the same leaf code, so there is nothing to specialise.
37. **(round 8) `catP` cache size** 2^18 / 2^19 / 2^20 vs 2^21: within ±4% noise in both directions. Kept 2^21.
38. **(round 8) Generic `P_dp` cloned per (RULE, rank, straight)**: Checkered −2.5% (two runs), others ±1%. Kept (it costs nothing), but it is not a lever.
39. **(round 8) `SUFCUT=0` with the new build**: Standard races 1–2% faster without the memo, Painted 12% and Plasma 6% slower, exact action 20% slower. Kept on.
40. **(round 8) Code-search candidates that lost**: restructuring `dp1_step_t` (decode once, precomputed per-rank weight tables, fused key building: 0.98–1.08×) and a per-call direct-mapped cache in front of the memo (0.92–0.98×, superseded). The transition itself is not the bottleneck; the number of states and the memo's memory traffic are.

---

## 10. Bugs already hit (how they were caught)
- Suffix-memo descriptor packed in a u64: at cut 8 (7 ranks × 10 bits) it overflowed, distinct suffixes collided, and the test action came out 0.5183 instead of 0.5261. Caught by comparing values across cut ranks; fixed with a u128 descriptor. **Always compare exact values across a tuning knob's settings.**
- `set_state_inc` aggregation table sized for keeps ≤ 7 cards; Painted keeps up to 9. Caught by reading the code before the Painted run; sized for 10.
- Wheel straight flush: the run and `hA` were cleared too early → `validate`/`finddiff`. The collapse rules in 3.1 are the corrected ones.
- Union vs intersection: `P_dp` with several categories is the union; treating it as an intersection gave negative probabilities.
- Python slice edits deleted code once: **edit `v2.c` only by replacing exact, unique snippets with asserts** (the refactor did this).
- Abandoned masks decoded with Standard indexing → a false "DFS bug".
- `set_state_inc` overflow for keep-7 actions (tables sized for 5 kept cards) → ASan.
- `exact2` counters not reset for an already-winning opening (fixed in the refactor).
- `%lu` with u64 on macOS (harmless on LP64, now fixed via `inttypes.h`).
- `rules.py` is ground truth: C rules are checked indirectly through edges built from `rules.evaluate`.

---

## 11. Open questions
- "Junk goes first" at ≥ 2 discards (9.3): could be checked exhaustively on small decks with the exact d = 2 solver.
- Discard 1 never optimal at the last discard: 0 of 3,666 non-winning states; unproven.
- A better screening proxy than p0 (the optimum ranked 13th once).

---

## 12. Next steps (ranked; details, proofs and benchmark designs in `RESEARCH_4d.md`)

Every step: prototype on an isolated replay first, require bitwise-equal values, port into `v2.c` by exact-snippet edits, then pass `tests/regress.sh` with an empty diff.

**Done in round 5** (section 6): the Painted `P_ie` path, Checkered in C, the suffix memo (RESEARCH_4d #1: DP −30%, not −40%), and aggregated `set_state_inc` corrections (#2). Result: 1.55× on the test action, 1.5× fully exact, 1.26× on CERT; Painted 9×.
**Done in round 6:**
- Exact path: lazy re-keying in V1, the nibble `catP` profiles, bet samples via `set_state_inc` + `P_ie`, the see-ahead bound via `P_ie`.
- Approximate path: a ~5 s budgeted mode for 2–4 discards with an unbiased value and SE (3.9, 7.4). Its parts: parallel and Sequential Halving top level, leaf contexts, dynamic handout, exact leaves, P(m+5) top shortlist, lazy exact shortlist.
- Reference data in `results/round5/`. Rejected with measurements: 9.22–28.

0. **Approximate mode (3–4 discards), by measured leverage:**
   - Leaf V1 is ~80% of the time, so every V1 speedup converts directly into more samples.
   - The remaining d = 4 misses (≤ 0.44 pts) are top-level picks at ~100 re-score samples. Budget split (`RACE_FRAC`) and inner shortlists for d = 4 are untuned.
   - Variance-adaptive allocation (SHAdaVar) or stratified sampling (9.11) now target 100% of the time, but the value SE is already 0.1–0.3 pts.
1. **Painted (largest remaining cost):** its time is V1 on non-winning draws (~165 µs each: 17 exact keep evaluations and 164 catUB per state). Ideas:
   - a bound between catUB and `P_exact`, e.g. catUB minus provable overlaps;
   - its see-ahead bound for 15-card hands via inclusion–exclusion with triple terms (it uses the uncached 4-suit `P_dp` today: 2,042 calls, 20 CPU-s over 4 openings).
2. Better screening for the exhaustive order (racing a top-20 shortlist with betting bounds), to cut non-winner exhaustive solves (21% of Standard CERT time, mostly near-ties).
3. A specialised 2-group DP for the two-flush term at 11–14 cards (the see-ahead bound's remaining cost on Standard; ~6% of CERT).
4. ~~Table-driven flush/run transitions in `dp1_step`~~: tried in round 8's code search, 0.98–1.08× (9.40). The counting loop's levers are fewer states and memo traffic (section 14).
5. ~~Erratic in C~~: done in round 8 as `v2e` (section 15). Still missing there: exact modes (`exactK`/`exact2`/CERT need a `.grp` and copy canonicalisation for k copies) and duplicate-keep merging in races.

---

## 13. Round 7 (2026-12-15): combined time

**Metric.** In play you follow a discard, then ask again with one discard fewer, and so on. **Combined time** = the sum of the solver's wall times over one round played by following its advice (d = 1 is exact and takes ~20 ms). **Accuracy** = regret per round in points of P(win): for every state the configs disagree on, all their picks are valued by one paired `evalK` run (shared draws, the round-6 inner policy `3 8 16` with `RESCORE_IN=8`, CV; NEVAL 4096/2048/512 at d = 2/3/4), and regret = value(reference pick) − value(pick), summed over the round's states, averaged over rounds. The reference is the old setting at 20 s. Ranking configs doesn't depend on the reference (it's a common offset).

**Harness** (`experiments/combined/`): `bench.py gen <cfg> <d> g0 g1 out` plays seeded Standard rounds (deck order from `random.Random(1000003 g + 17)`), calling `v2` exactly like the overlay; `bench.py run|eval|report` replays every recorded state (d ≥ 2) under other configs, evaluates, and prints the table. Data: `results/round7/` (40 rounds at d = 3: 50 solver states; 30 rounds at d = 4: 48 states; trajectories from the old 5 s setting).

**Results** (14 workers, M4 Pro, Standard):

| Config | d = 3: s/round | regret (pts/round) | same pick as ref | d = 4: s/round | regret | same pick |
|---|---|---|---|---|---|---|
| old overlay setting (5 s) | 6.18 | 0.003 | 49/50 | 7.58 | 0.203 | 38/48 |
| reference (old setting, 20 s) | 24.0 | 0 | 50/50 | 31.1 | 0 | 48/48 |
| + pool + CV + adaptive (5 s cap) `pad5` | 1.14 | 0.000 | 50/50 | 4.74 | 0.143 | 41/48 |
| **+ light inner, `RESCORE_IN=4` (`pil5`, new overlay setting)** | **0.90** | 0.021 | 48/50 | **4.52** | **−0.004** | 46/48 |
| + light inner, `RESCORE_IN=0` (`pil05`) | 0.89 | 0.018 | 49/50 | 3.85 | −0.013 | 46/48 |
| same as pil5, EOC stop (`pilec5`) | 0.70 | 0.027 | 46/50 | 4.01 | −0.008 | 43/48 |
| old setting at 2.5 s / 1.25 s | 3.06 / 1.51 | 0.004 / 0.011 | | 3.91 / 2.23 | 0.315 / 0.625 | |

So: **6.9× less combined time at 3 discards and 1.7× at 4 discards, with d = 4 regret going from 0.20 to ~0 pts/round.** Regret SEs (evaluation noise only) are ~0.01 pts/round; with 40/30 rounds, differences under ~0.03 pts/round aren't resolved. Shown value vs independent evaluation of the same pick (mean): pil5 −0.11/−0.19 pts at d = 3/4 (honest lower bound, as designed), pil05 +0.22/+0.25 (optimistic).

**Confirmation on fresh rounds** (`results/round7/t2_*`: 160 rounds at d = 3, 100 at d = 4, played with pil5 itself; regret relative to pil5's own picks, positive = worse; `bench.py report <traj> traj <out>`):

| Config | d = 3: s/round | regret | d = 4: s/round | regret |
|---|---|---|---|---|
| **pil5 (new overlay setting)** | **1.28** | 0 | **4.97** | 0 |
| old setting at 5 s (with the pool) | 5.86 | −0.012 | 8.47 | +0.085 |
| pil05 (no inner re-score) | 1.27 | −0.011 | 4.37 | −0.010 |
| pil5 with top shortlist 8 (`pis8_5`) | 0.97 | +0.022 | 4.56 | +0.085 (rejected) |

Win rate following pil5: 142/160 (d = 3), 96/100 (d = 4).

**What each piece does (all bit-identical to the old code when off; regress clean):**
1. **Persistent worker pool** (`RACE_POOL`, default on): the top level used to fork 14 fresh workers for every batch, so every memo table (catP, suffix memo) started cold and was thrown away after ~2 samples. Now workers are forked once per solve and fed batches over pipes; jobs carry (K, m, seed, s), so every sample is the same as before (checked: identical output pool/fork/serial, with and without CV). Same 3 s on opening A: **6.6× more V1 calls at d = 2** (12k → 81k), 1.46× at d = 3. `evalK` uses it too.
2. **Control variates** (`RACE_CV=1`): each sample of keep K on draw X also returns c = P(K ∪ X wins with m′ more cards), whose exact mean is P(K, m + m′) (one `P_see` per keep; under `COND` the means transform like the values). The value v − β(c − mean) keeps its expectation; β is one pooled within-keep fit, refitted after every batch; re-scoring uses the race's β (independent, so still unbiased). Measured variance cut on the **paired differences** that drive the race: **2.6–2.8× at d = 2, 1.85× at d = 3** (correlation 0.84 / 0.74); m′ = 3–4 best, m′ = 2 nearly as good. At d = 2 the control is an exact count by one edge scan (`cv_count`: single completing cards + distinct completing pairs; equal to `P_see` on every sample; now the `cvcheck` mode in the regression suite), ~50× cheaper than `P_see`, which cost ~45% of a leaf sample. Net at d = 2: 3.1× fewer samples for the same SE.
3. **Adaptive stop** (`RACE_ADAPT=1`): after each batch, every rival is compared with the leader on paired differences; mean + z·SE < 0 drops it (while more than `RACE_TOPN` remain); the solve stops when each rival is either clearly worse or within ε = 0.1 pt (z = 2.5, ≥ 16 samples). Re-scoring then gets (1 − RACE_FRAC)/RACE_FRAC of the time actually used. Typical times: d = 2 0.07–0.3 s, d = 3 0.6–1.5 s; near-ties run to the cap. At d = 4 it mostly runs to the cap (near-ties everywhere), so there the gain is throughput: the light inner level `3 4 8` instead of `3 8 16` doubles samples per second and did not cost picks.

**Bug hit and fixed (keep in mind):** a constant control (all c equal) leaves rounding noise of ~1e-27 in Σ(c − c̄)², and β = Sxy/Sxx then came out arbitrary (0.12–0.84), shifting values by several points (seen as a +1.8 pt bias when pool workers didn't know the top depth and returned c = 0). Fixed twice: the workers now get `CV_TOPD` before the fork, and β is set to 0 unless Sxx > 1e-12·n. **Always compare a variance-reduction change's values against the plain estimator on the same state.**

**Next ideas (ranked):**
1. More rounds (≥ 200 at d = 3, ≥ 100 at d = 4) to resolve regret differences < 0.03 pts/round; generate trajectories with the new setting (cheap now).
2. d = 4 still spends ~4–5 s per round: (shortlist 8 at the top was tried: +0.085 pts/round, rejected) (a P(K, m + 5) shortlist inside the inner d = 3 level was tried: rejected, 9.33) try CV inside the d = 3 inner level with the edge-scan control.
3. Other decks (Abandoned, Checkered, Painted, Plasma) under the new setting: untested in this round. Checkered's `P_see` is the generic DP (control at d ≥ 3 costs more there).
4. Speculative work during the player's think time is not useful: the next state depends on the unknown draw and afterstates never repeat (7.3).
5. Timing caveat: compare configs only interleaved on the same states (`bench.py runmany`) and on an idle machine. The busy-machine numbers of this round were 10–15% slower and flipped the multifidelity verdict at d = 4.
6. What bounds d = 4 now is near-ties, not variance: the multifidelity control (9, item 34) cut the SE further and saved nothing. The levers left are the indifference zone (a larger ε at d = 4, with its regret measured on ≥ 100 rounds) and a fully sequential paired procedure with a proper error guarantee (Kim–Nelson style) in place of the z/ε rule.

**Recheck on an idle machine (2026-12-15).** Earlier round-7 timings ran while the machine was also in use (and a Docker VM was up). Rechecked with only the game, Steam and Claude open; every comparison interleaved (variants rotate within each repetition), so drift hits all alike.

*Throughput of the settings in the tool* (V1 leaf evaluations per second over a 3 s budgeted solve, overlay settings, opening A at d = 2/3 and a recorded d = 4 state; median of 5, run-to-run spread 3–5%; relative to the overlay setting = 1.00; base 41k / 31k / 30k V1/s):

| Switched off / changed | d = 2 | d = 3 | d = 4 | Verdict |
|---|---|---|---|---|
| worker pool (`RACE_POOL=0`) | 0.06 | 0.50 | 0.90 | keep: 16× at d = 2 (6.6× measured on the busy machine) |
| `THREADS` 10 / 12 (vs 14) | 0.94 / 0.98 | 0.90 / 0.95 | 0.85 / 0.93 | keep 14: the E-cores do add 6–18% now (item 19's "flattens past 10" was a busy-machine artefact) |
| leaf contexts (`RACE_INC=0`) | 0.98 | 0.91 | 0.91 | keep |
| lazy proxy (`LAZYPROXY=0`) | 0.99 | 0.50 | 0.50 | keep (it pays inside every inner race) |
| suffix memo (`SUFCUT=0`) | 0.99 | 1.03 | 1.02 | no gain in racing (it was an exact-solve speedup); longer test below |
| specialised DP (`NODP1=1`) | 0.70 | 0.66 | 0.66 | keep |
| control variates (`RACE_CV` unset) | 1.05 | 1.04 | 0.98 | keep: costs ≤ 5% throughput for a 2–3× variance cut |

Follow-ups, 8–10 interleaved repetitions at d = 3 / d = 4: `SUFCUT=0` 1.018 ± 0.010 / 1.031 ± 0.005; 16 workers on the 14 cores 1.029 / 1.051; `SUFCUT=0` with 14 / 16 / 18 / 20 workers 1.028 / 1.068 / **1.073** / 1.068 (d = 3) and 1.033 / 1.081 / **1.113** / 1.123 (d = 4). Neither knob changes any value: the suffix memo is exact, and samples don't depend on `THREADS`. Workers wait at every batch boundary, and a few extra processes fill those gaps. **End to end it buys nothing** (`pilst5` = overlay setting + `SUFCUT=0 THREADS=18`, interleaved with `pil5` on the same states, `results/round7/o4_*`): d = 3 −0.003 ± 0.042 s/state, d = 4 +0.07 ± 0.06, same picks. The adaptive stop at d = 3 is limited by near-ties and per-solve fixed costs, and d = 4 runs to the cap. The overlay keeps 14 workers and the suffix memo.

*Combined time, interleaved* (`bench.py runmany`, `results/round7/o3_*`; d = 3: the first 64 rounds of `t2_d3`, 104 states; d = 4: the first 70 rounds of `t2_d4` for `pil5`/`pmf5`/`pie5`, 35 rounds for the rest; regret vs `pil5`'s picks, paired evalK as before):

| Config | d = 3: s/round | regret (pts/round) | d = 4: s/round | regret |
|---|---|---|---|---|
| **`pil5` (overlay setting)** | **1.10** (1.28 on the busy machine) | 0 | **4.88** (4.97) | 0 |
| heavier inner `3 8 16` (`pad5`) | 1.86 | +0.001 | 5.30 | +0.094 |
| no control variates (`pilnocv5`) | 1.78 | −0.003 | 5.52 | +0.064 |
| no adaptive stop (`pilnoad5`) | 6.06 | −0.019 | 8.72 | +0.005 |
| EOC stop (`pilec5`) | 0.77 | +0.034 | 4.32 | +0.044 |
| shortlist 8 (`pis8_5`) | 0.89 | +0.017 | 4.84 | +0.090 |
| ε = 0.003 (`pie5`) | 0.84 | +0.037 | 4.56 | **0.000** (139/139 same picks) |
| multifidelity (`pmf5`, 9.34) | 1.44 | −0.007 | 4.57 | +0.018 (5 differing picks) |

Every piece of the overlay setting holds up: dropping any one costs time (1.6–5.5× at d = 3) or picks (d = 4). The idle machine reversed one verdict in part: multifidelity is now 6% *faster* at d = 4 (−0.21 ± 0.10 s per d = 4 state) but still slower at d = 3 and slightly worse in picks, so it stays out. ε = 0.003 is free at d = 4 (identical picks, −6.5%) but costs picks in 3-discard rounds; most of its d = 4 saving comes from the d = 3 states that follow, which the overlay can't tell apart from 3-discard openings.


**Cleanup (end of round 7).** Removed from `v2.c`: the rejected knobs `RACE_BATCH` (fixed at 2), `RACE_CV=2` and `RACE_CVB`, `RACE_DYN` with its static work assignment, the `cvdump` mode and `LAST_X` (data for 9.30/9.34; recoverable from commit ad20471), the multifidelity prototype (9.34), and a dead variable in `RACE_DUMP`. `CVCHECK` became the `cvcheck` mode, which is now in the regression suite together with control variates through the pool (checked equal to per-batch forks and to 7 threads) and `evalK`. Bugs fixed: `race` printed the previous opening's `se`/`raw`/`nrs` when a race had a single candidate; `evalK` wrote past its buffers for `NEVAL` > 65,536 (now clamped); the overlay showed random advice when it couldn't find `v2` (it now says the solver is missing); `experiments/combined/sim.py`'s `prod` config still had the round-6 settings. Elsewhere: Python tests moved to `tests/` (pinned Erratic group orders instead of an always-true assertion); unused helpers `hypergraph.edge_str` and `symmetry.describe` removed; the round-4d instrumented copy and its data moved to `archive/round4d/`. All earlier golden outputs are unchanged.


---

## 14. Round 8 (2026-12-15): kernel speed, specialisation, code search

Every change below leaves every output bit-identical (`tests/regress.sh` diff empty after each step; 0 warnings). Timing tool: `experiments/specialize/kbench.py <reps> <tasks|all> <bin...>` runs fixed-work tasks (exact action, CERT, races at d = 2/3/4 on Standard, Painted, Abandoned, Checkered and Plasma openings) on several binaries, interleaved with rotating order, checks that all binaries print the same output, and reports median times. Idle machine (only the game, Steam and Claude open).

**Result, original (round-7) build vs round-8 build** (3 interleaved repetitions, medians):

| Task | Round 7 | Round 8 | × |
|---|---|---|---|
| exact test action, 1 thread | 1.79 s | 1.50 s | 0.84 |
| CERT, 4 Standard openings | 7.90 s | 6.18 s | 0.78 |
| race d = 2 / 3 / 4, 14 workers (fixed sample counts) | 0.40 / 1.74 / 4.20 s | 0.23 / 1.04 / 2.52 s | 0.58 / 0.60 / 0.60 |
| race d = 3, 1 thread | 2.82 s | 0.94 s | 0.33 |
| Painted race d = 2 / 3, CERT | 0.88 / 3.01 / 25.9 s | 0.59 / 1.67 / 17.2 s | 0.67 / 0.55 / 0.67 |
| Abandoned / Checkered / Plasma race d = 3 | 0.63 / 2.53 / 3.83 s | 0.54 / 1.91 / 2.09 s | 0.86 / 0.76 / 0.55 |

**Combined time per round** (the section-13 metric; overlay setting `pil5`, both binaries interleaved state by state on the same recorded states, `experiments/specialize/combined.py`; the first 62 rounds of `t2_d3`, the first 40 of `t2_d4`):

| | Round 7 | Round 8 | × | picks |
|---|---|---|---|---|
| 3-discard rounds (s/round) | 1.23 | **0.72** | 0.59 | 104/104 the same |
| 4-discard rounds (s/round) | 5.19 | **4.73** | 0.91 | 72/80 the same, regret −0.012 pts/round (paired evalK) |

At d = 4 the top level mostly runs to the 5 s cap (near-ties), so there the speedup becomes more samples per solve rather than less time; the inner d = 3 and d = 2 states got 0.74× and 0.71×.

**What changed, in order of measured effect** (each measured interleaved against the previous build):
1. **Suffix memo 2^20 → 2^16 slots** (`SUFCAP`, now overridable with `-D`): 8–14% faster everywhere; 1 thread d = 3 much more (each worker process paid page faults on a 25 MB table). 2^15–2^17 are within noise of 2^16.
2. **Code search on the counting loop** (below): a further 13–25% (Plasma 25%).
3. **Lazy top shortlist at d ≥ 3** (`LAZYTOP`, default on, off for Checkered): every keep first gets a cheap union bound `P_ub` (P(U) + Σ_s [P(F_s ∪ U) − P(U)], ≥ the exact `P_see`, and equal to it when no two-flush term exists); exact `P_see(K, m + 5)` is then computed only, in parallel batches, for keeps whose bound can still enter the top 16. Same 16 keeps in the same order (ties by smaller K) as the full sort. Shortlist 0.28–0.31 s → 0.15–0.25 s; races 6–17% faster at d = 3/4. Abandoned was ~5% slower in one run and within noise in the next; Checkered (values ~0.99, bounds prune nothing) keeps the full sort.
4. **Per-rule, per-category clones of `P_dp1`** (`sufW_t`, `fwd_t`, `dp1_step_t` with RULE, useRank, useStr and the tracked flush as constants; 16 clones picked by a table): 3–13%. The generic `P_dp` got the same treatment (Checkered −2.5%, others neutral).
5. **Leaf contexts** (`enum_ctx_set`): buffers kept and grown instead of malloc'ed per call; only touched pair/card entries reset (no 64×64 sweeps); 1–6%. Then **a cache of 24 contexts** (`CtxS` slots, `LEAFCACHE`, default on): 64% of builds at d = 4 were repeats of an arm already built (revisited in the next halving round or the re-score); 2–5% at d = 3/4.

**AI code search on the counting loop** (AlphaEvolve-style, with Claude subagents as the mutation operator; `experiments/specialize/evo_eval.py`). Region: from `// ---- P_dp1` to the end of `P_dp1` (HT1 table, `dp1_step_t`, suffix memo, forward sweep). Gates for every candidate: 0 warnings, `dp1check` exactly 0 on Standard, Abandoned, Plasma and Checkered, `catcheck` exactly 0 on Standard and Plasma, and hidden checks against the golden files (exact V1 on 4,000 states, the exact test action). Generation 1: three agents with different briefs (memo/hash engineering, transition function, fewer states), two candidates each; all six passed. Timed (1-thread exact action / 1-thread d = 3 / Painted / Plasma / d = 4): fewer states C1 0.84–0.95×, C2 0.81–0.94× (best on Plasma), memo/hash A1 0.91–0.99×, A2 0.92–0.98×, transition rewrites 0.98–1.08×. Generation 2 merged the winners: **G2b = C1's state merging + A1's memo/tables + C2's Plasma-only tables**, 0.75–0.87× of the round-8 build before it; adopted after the full regression suite. What it does:
- **bt/bp canonicalisation** (`dp1_tabs`, `D1C0P/D1C0T/D1C1P`): bp (bt) only enters win tests that are monotone in it, so two values that pass the same tests at every remaining rank stay equivalent forever (T(max(b, c)) = T(b) ∪ T(c)); each is mapped to the smallest such value (e.g. RULE 0 bp 10 ≡ 11). Plus pruning of straight runs that can no longer reach 5.
- **RULE 1 deck-aware tables** (`D1P/D1T`, `D1_sN`, `D1_wN`): the same canonicalisation counting only ranks that still hold enough cards, and run/wheel reachability; they read only ranks below r, which are in the memo key.
- **Memo key 128 → 64 bits**: (flags, r, rank descriptor) is interned once per call to a small id (`sctx_*`; the id table and the memo are cleared together, so distinct sub-problems never share a key); entries are 16-byte {key, value}, key 0 = empty. The forward table packs generation, index and key into one 64-bit slot and stores states densely.
Losers are item 9.40. Takeaway: the transition is not the bottleneck; the number of states and memo memory traffic are.

**Ideas examined and not pursued** (with the reason):
- Per-deck builds and per-discard-count implementations: 9.36.
- A valid (anytime) betting stopping rule at d = 4: it would stop *later* than the z/ε rule, not sooner. In `t2_d4`, 72 of 98 d = 4 states run to the 5 s cap; the median top-two gap is 0.4 pt with a value SE of 0.22 pt, so the limit is near-ties, not variance. Worth doing only as a guarantee.
- Control variates inside inner levels: already measured (9.30). Active/variance-adaptive allocation: 9.11 and section 13.
- Keep ordering in CERT / a learned shortlist ranker: the lazy shortlist removed most of the shortlist cost; the ranker's ceiling (shortlist 8 at the top) cost picks in round 7 (+0.017/+0.090 pts per round).

**Red deck in the overlay** (`overlay/Sources/Solver.swift`): when the deck is Red (rounds start with 4 discards), the overlay passes `ADAPT_EPS=0.003`. Basis: section 13, `pie5` on 4-discard rounds gave identical picks on all 139 states and −6.5% time; on 3-discard rounds it cost picks, so other decks keep 0.001. Not re-measured with the round-8 build.

---

## 15. Round 8: Erratic deck (`v2e`)

**Rules that change.** An Erratic deck is 52 independent uniform cards, so card types repeat (seeds 0–2: up to 4 copies of a type, up to 8 cards of a rank). New hands become possible: Five of a Kind and Flush Five (they contain four of a kind, which already wins, so no new minimal winning sets) and **Flush House** (three of a rank and two of another, all one suit; (140 + chips) × 14 ≥ 2,128, always wins). Flush House *is* new: e.g. 4♠4♠4♠2♠2♠ wins although neither its full house (3·4 + 2·2 < 35) nor its flush (chip sum 16 < 40) does. Everything else (flush = top-5 chip sum with repeated ranks counted per card, straights on distinct ranks, rank hands on counts) is unchanged.

**Pieces** (all separate from the normal build; `erratic/build.sh` builds them):
- `erratic/mkprob.c`: builds the `.prob` for any multiset deck or pile (≤ 64 cards): all type multisets of ≤ 5 cards scored by a port of `rules.evaluate`, minimal winners kept, expanded to physical copies. Header rule 3. ~0.1 s per deck. `erratic/test_mkprob.py` checks it against the Python ground truth (seeds 0–2: identical type and physical edge sets; 1,487–2,543 type edges, 11,636–19,123 physical).
- `v2e` = `v2.c` with `-DERRATIC`: `RSM[r][s]` masks of all copies of a type; `P_dp1` counts per (rank, suit) (it already weighted e of rS group cards by C(rS, e)); its state gains 3 bits (suited triple seen, ranks with a suited pair 0–2) in the free top of the 32-bit key, so the forward table and the memo use 32 state bits (`H1KB`); the memo's rank descriptor widens to 14 bits per rank. `erratic/kernels.h`: a count-based generic DP `P_dp_err` (with Flush House) and a category memo with 256-bit keys (`catP_err`). The two-flush shortcuts that assume one card per (rank, suit) (`pair_direct`, the cached `catP2`) fall back to the generic DP, and the Abandoned shortcut (`NT == 40` ⇒ no straights) is off (a pile can hold 40 cards).
- **Zero cost to the other decks:** every hook is `#ifdef ERRATIC` or a macro that expands to the old text; `otool -tV v2` is byte-identical with and without the Erratic code, and the golden outputs are unchanged.

**Validation** (`tests/regress.sh` section 9, golden files `erratic_*`): generator vs Python; `validate` (DP vs DFS over the physical edges, i.e. the ground truth), `catcheck` and `dp1check` exactly 0 on the seed-0 deck and on a 38-card mid-round pile; a fixed race. Mutation check: with the Flush House win removed, `validate` fails on seeds 0 and 2 (|DP − DFS| ≈ 3e-6), so the tests do exercise it.

**Speed and values** (overlay setting, 3 random openings per deck, 3 discards): seeds 0/1/2 take 0.4–1.1 s per opening (one near-tie ran to 4.9 s), Standard 0.2–0.7 s. Win chances are high: 0.93–0.99 at 3 discards (duplicates make quads and full houses easy).

**Overlay** (`Solver.swift`): Erratic builds the problem from hand + draw pile at every scan (the minimal winning sets of a sub-multiset are exactly the full deck's sets that fit in it, so no memory of the starting deck is needed), writes it once per distinct pile to the temporary directory with `erratic/mkprob`, and solves with `v2e`. It needs the draw pile (hover the deck), as for every deck. `Prob.index` now holds a list of copies per (rank, suit).

**Not done:** exact modes for Erratic (`exactK`, `exact2`, CERT need a `.grp`; with no suit symmetry, the useful group is copy permutations, i.e. `copy_canon` generalised to k copies); merging keeps that differ only in which copy is kept (correct today, just repeated work); per-deck win-rate tables for Erratic (each run has its own deck, so only a distribution over decks makes sense).

