# HANDOFF: Balatro round-1 solver (state as of 2026-12-14, after round 4 + refactor)

Read this first. Everything here was measured; the "tried and rejected" list (section 9) is there so nothing gets re-tested. Older raw notes are in `archive/` (`HANDOFF_round4_raw.md`, `NOTES.md`). **This file supersedes them.**

---

## 0. Quick start (Apple M4 Pro, 14 cores: 10 P + 4 E, 24 GB, arm64)

```bash
cd balatro_r1
python3 -m venv .venv && .venv/bin/pip install numpy python-igraph    # once
.venv/bin/python test_rules.py && .venv/bin/python test_symmetry.py  # builds cache/edges_*.pkl (~20 s)
.venv/bin/python export_problems.py                                   # cache/<deck>.prob
.venv/bin/python -c "import rules,symmetry as sy
for f in (rules.standard,rules.plasma,rules.abandoned):
    p=f(); o,g=sy.automorphisms(p); el=sy.closure(g,len(p.types))
    open(f'cache/{p.name}.grp','w').write(f'{len(el)} {len(p.types)}\n'+'\n'.join(' '.join(map(str,e)) for e in el)+'\n')"
clang -O3 -mcpu=native -Wall -Wextra -o v2 v2.c -lm                  # must compile with 0 warnings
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
| `test_rules.py`, `test_symmetry.py` | Threshold tests, closed-form edge counts, group orders, orbit counts. |
| `export_problems.py` | Writes `cache/<deck>.prob` for C. |
| `decode.py` | Standard mask → cards. |
| **`v2.c`** | **The solver** (~1,050 lines, single file, global state, fork-based parallelism). Section 3. |
| `tests/regress.sh`, `tests/golden/` | Regression suite with golden outputs (section 5). |
| `experiments/` | Round-4d instrumented copy `v2_exp.c` (dumps, node census, phase timers), `canon8.py`, category-8 dump. **Not** the solver. |
| `RESEARCH_4d.md` | Research and experiment plan for the next speedups (section 10). |
| `results/` | Current reference data (section 8); `results/history/` holds superseded runs. |
| `archive/` | Old sources and notes: `v1.c` (first exact last-layer solver, independent-set DFS, ground truth), `v2_round2.c`, `v2_round3_pre_mac.c`, `v2_round4_cert{1,2,3}.c`, `v2_round4_pre_dp1.c`, **`v2_round4_pre_refactor.c`** (last version with all removed modes), `draw_equiv.py`, `NOTES.md`, the old handoff. |

### 2.1 Data conventions
- **Card mask:** u64, bit i = type index i in `rules.Problem.types`. Standard: i = 4·(rank − 2) + suit, suits S, H, C, D. **Abandoned has 40 types (2–10, A), so its indices differ; never decode Abandoned masks with Standard indexing** (that once produced a false "bug").
- `.prob`: line 1 `n_types n_edges rule` (rule 0 = target 300, 1 = Plasma); then `rank suit chips` per type; then one edge mask per line.
- `.grp`: line 1 `n_elems n_types`; then one permutation per line (image of each type index).
- **Painted** = `Standard.prob` with 10-card hands; hand size is always `popcount(H)`.
- **Checkered and Erratic are not supported in C** (duplicate cards break single-bit masks); Python handles them.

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
- **`CAT` bits:** 0–3 flush/SF in suit s; 4 rank hands (FH, quads, Plasma trips and two pair); 5 straights; **bit 6 = test flag that disables shortcuts**. Explicit suits are enumerated card by card. Other suits are counted per rank if bit 4 or 5 is on, otherwise lumped into one blank pool. **With several categories, `P_dp` returns the union, not the intersection.**
- Used for: final hands of ≥ 10 cards (Painted, via `P_ie`); the see-ahead bound `P_dp(K, m+5)`; p0 (P(win right after the draw)) for action ordering; and as the reference in the checks.

### 3.2 `P_dp1(K, m)`: the same DP for ≤ 1 explicitly tracked suit
Identical transitions. The state is packed into 29 bits (`drawn 4 | grun 3 | anyA 1 | bt 4 | bp 4 | cnt 3 | sum 6 | run 3 | hA 1`), stored in a generation-stamped open-addressing table (no clearing). Every cached category uses it. `NODP1=1` falls back to `P_dp`. Checked by `dp1check` (0 difference).

### 3.3 `P_ie(K, m)`: exact inclusion–exclusion (final hands ≤ 9 cards)
Two suits can't both hold 5 cards, so the flush events F_s are disjoint. With U = rank hands ∪ straights:
**P(win) = P(U) + Σ_s [P(F_s ∪ U) − P(U)]**, summed only over suits that can still reach 5. Final hands ≥ 10 cards → `P_dp` with CAT = 0x3f.

### 3.4 `catP(K, m, which)`: global memo (2²¹ slots, flushed at 70% load)
The key holds exactly what the value depends on. Per-(K, deck) profiles are cached across consecutive calls.

| which | Term | Key |
|---|---|---|
| 0–3 | flush/SF of suit s | (kept ranks in s, deck ranks in s, m, #other deck cards); suit index not in key |
| 4 | rank hands | per-rank (kept, deck) counts, m |
| 5 | straights | per-rank (kept?, deck count), m |
| 6 | U | per-rank counts, m |
| 8+s | F_s ∪ U | suit-s masks + per-rank counts, m (suit index not in key) |

`catUB(K, m, stop)` = Σ of category terms, an exact upper bound with early stop. `CATPROF=1` (with `exactK`) prints calls, misses and DP time per category.

### 3.5 `P_dfs(K, m)` and `P_exact`
Independent-set counting over the relevant edges from `set_state`. `P_exact` uses `P_dfs` for m ≤ `DFS_MAX_M`, else `P_ie`. **`DFS_MAX_M = 3` in sampling modes, 0 in exact modes** (`exactK`/`exact2`; env `DFSMAX` overrides). This is measured: 20.2 → 12.7 s on the old machine.

### 3.6 `set_state(H, R)` and `set_state_inc`
`set_state` scans the edge list `EL`/`NEL` and builds, by subset-sum (zeta) transforms over the hand's local bit positions:
- `F[kl][j]` = # edges with hand part ⊆ kl and deck part of size j
- `U[m][kl]` = union of hand parts usable with m draws

It returns 1 if H already wins. Local masks come from PEXT (x86 BMI2) or byte lookup tables (arm64).

`set_state_inc` is used only inside `exact_chance_part` when `DFS_MAX_M == 0`:
- Per action, a base table holds every edge's (K-part, deck size); per draw, only edges touching the drawn cards X are corrected.
- F stays exact. U keeps stale contributions (a superset), which only weakens the junk filter, so V1 stays exact.
- It does not build the `rel*` lists, so `P_dfs` can't be used there.

### 3.7 `V1(H, R, &bestK)`: exact value with one discard left
1. Enumerate keeps with |K| from hs − 5 to hs − 1.
2. **Junk-keep dominance** (proven at the last discard only): skip a keep holding a card in no usable edge if that card could be dropped (`kl & ~U[m][kl]`).
3. Union bound per keep from F. Visit keeps in bound order via a max-heap: O(n) build, pop on demand.
4. Stop when bound ≤ best. For m ≥ 3, skip a keep if `catUB` ≤ best; otherwise evaluate `P_exact`.
5. `TOPK > 0` = approximate (only the first k keeps). `NOCAT=1` disables catUB.

Measured: 2.8 exact keep evaluations and 13.9 catUB calls per V1.

### 3.8 Exact two-discard solve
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
  - **Betting test** (Waudby-Smith & Ramdas): H0: E[V1 | no immediate win] ≥ thr = (best − p0)/(1 − p0). Draws are sampled conditional on no immediate win by rejection.
  - Capital ∏(1 + λᵢ(thr − xᵢ)) with predictable λᵢ = clip(g/(σ̂² + g²), 0, 0.5/(1 − thr)), g = thr − μ̂, using a prior pseudo-observation (μ = thr, σ² = 0.25).
  - By Ville's inequality, stopping at capital ≥ 1/δ errs with probability ≤ δ at any stopping time. Phase 1 runs ≤ `BET_MAXN` = 1,024 samples on one core; `bet_deep` continues up to 131,072 in parallel batches, with λ fixed per batch (still predictable).
  - An action whose estimate is within 0.2 pts of the incumbent stops sampling and is solved exhaustively.
  - Sample i uses its own seeded stream, so results are independent of `THREADS`.

### 3.9 `race`: approximate solver for any d
p0 shortlist, then successive halving with common random numbers; an action is dropped when its paired mean difference to the leader is below −z SE. `COND=1` samples only non-winning draws and uses p0 + (1 − p0)·mean (unbiased; needs proxy_extra = 0). Recursive for d ≥ 3. `RACE_DUMP=1` prints every shortlisted action at the top level.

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
| `race` | `d`, then per depth 2..d `shortlist n0 nmax proxy_extra z`, then `v1topk`; stdin openings | `H value K seconds samples V1calls` |
| `vsample` | `H K n` | `X win V1` for n uniform draws (stratification data) |

**Environment:** `THREADS` (worker processes, default 1, max 64), `CERT`, `BET_MAXN`, `COND`, `RACE_DUMP`, `PROGRESS`, `DFSMAX`, `NOCAT`, `CATPROF`, `NODP1`.

**Recommended runs:**
- Exact-in-practice, 2 discards: `CERT=1e-9 THREADS=14 ./v2 cache/Standard.prob exact2 < openings`
- Fully exact: `THREADS=14 ./v2 cache/Standard.prob exact2 v < openings`
- Approximate, 2 discards (config B + COND): `COND=1 ./v2 cache/Standard.prob race 2 5 32 256 0 2 5`
- Approximate, 3 discards (fast config): `./v2 cache/Standard.prob race 3 5 16 64 0 2  3 8 32 0 1.5  3`

---

## 5. Validation (run after ANY change to `v2.c`)

`tests/regress.sh ./v2 <outdir>` then `diff -r tests/golden <outdir>` must be empty (~2.5 min on 14 cores). It covers:
- `validate`, `catcheck` and `dp1check` on Standard, Abandoned and Plasma; Painted `validate`
- the V1 regression on 4,000 states (values and keeps)
- `bench_v1` values
- `exactK` (THREADS = 1 and 14)
- fully exact `exact2` on opening B with its per-action log
- CERT on the 9 openings plus one Abandoned and one Plasma opening
- `race` at d = 2 (9 openings) and d = 3 (2 openings)
- `vsample`

Timings are stripped; everything else is deterministic (checked by running it twice).

Also:
- Build with `-Wall -Wextra` (0 warnings).
- After memory-touching changes, run an ASan/UBSan build: `clang -O1 -g -fsanitize=address,undefined`.
- After changing hand-evaluation semantics, cross-check against `rules.py`.
- A change that intentionally alters outputs must say why, and regenerate the golden set with `tests/regress.sh ./v2 tests/golden`.

Totals validated so far:
- DP = DFS on ~60,000 random keeps (all four decks)
- `dp1check` 0 difference on 99,000 tests
- V1 bit-identical on 4,000 states since round 2
- `v1.c` matched brute force on 12 hand-checked keeps

---

## 6. Performance (M4 Pro unless noted)

| Quantity | Now | History |
|---|---|---|
| Test action `exactK 141287546224992 141287546159104` (keep 4/draw 4, 98,591 orbits), 1 thread | **2.7–2.9 s** | old machine 11.7 s; Mac start of round 4: 7.0 s |
| Opening A keep-3 winner (745,888 orbits), 14 workers | **3.1 s** | 6.5 s |
| Fully exact opening A, 14 workers | **153 s** | 313 s; old machine > 20 min, never finished |
| CERT, 9 openings (mean per opening) | **3.27 s** | 12.1 → 5.6 → 3.27 s |
| V1 on a random state (5 removed), old machine | 0.52–0.56 ms | 490 ms in round 1 |
| race B + COND, d = 2, old machine | 0.22 s/opening | |
| race fast config, d = 3, old machine | 3–8 s/opening | |

**Where exhaustive time goes now** (test action, 1 thread, 2.7 s):

| Piece | Time |
|---|---|
| `set_state_inc` per-edge corrections | 0.54 s |
| `set_state_inc` zeta transforms | 0.18 s |
| DP category 8 (F_s ∪ U): 133k misses (~16–18% of calls), 38.7M states, ~7.4 µs/miss | ~1.0 s |
| DP categories 0–6 (miss rates ≤ 4%) | ~0.25 s |
| V1 loop, heap, `catP` lookups, `catUB` | ~0.7 s |

`P_dp1` is **compute/branch-bound, not memory-bound**: layers hold ≤ 290 states (98% < 64), table size 2¹⁰–2¹⁴ changes time < 8%, ~25 ns ≈ 110 cycles per state expansion. Hardware counters were not available (no Xcode/Instruments, no root).

**CERT time split** (9 openings, before the DP work; proportions still roughly hold): winner exhaustive 54%, non-winner exhaustive 25% (mostly the first-by-p0 incumbent, gap 1.1–1.75 pts, plus near-ties 0.26–0.65 pts), screening 21% (of which sampling ~10%).

**Per-deck speed (2026-12-14, M4 Pro, `v2.c` md5 64b5f1d2…).** Random openings from `random.Random(2026)` (9 Abandoned 8-card, 6 Painted 10-card, of which 2 already win); Standard uses `openings9.txt`.

| Deck | CERT d = 2, 14 thr (per opening) | race d = 2 B+COND, 1 thr | race d = 3 fast config, 1 thr |
|---|---|---|---|
| Standard | 0.5–5.8 s, mean 3.3 s (29.7 s for 9) | 0.089 s | **1.47 s measured** (0.69–2.39 s; 13.2 s for 9) |
| Abandoned | 0.1–0.6 s, mean 0.33 s | 0.024 s | ~0.4 s (estimate: × 16.6, the Standard d3/d2 ratio) |
| Painted | **48–405 s, mean 250 s** (4 non-winning openings) | 0.19–0.55 s | ~5–9 s (estimate) |
| Checkered | not supported in C (duplicate cards) | — | — (estimate ≈ Standard: same 52 cards, hand 8) |

- **Painted is slow because of `P_ie`'s ≥ 10-card fallback.** With 10 cards, `P_ie` calls the uncached 4-suit `P_dp` (CAT = 0x3f) on every exact evaluation. `sample` on `exactK 283794796708384 2319819210752` (THREADS = 1) puts 12,524 of 12,915 samples (97%) in `P_dp` under V1. That is ~16k calls/s, ~60 µs each.
- **Only 3.1% of those calls can hold two flushes.** 22.5k of 716k need K ⊆ suits s ∪ t, with both suits able to reach exactly 5 and m = (5 − k_s) + (5 − k_t); counted in a scratch copy. In the other 97%, the flush events are still disjoint, so the cached `P_ie` formula is exact. See next step 0.
- **Exact d = 3 is out of reach by ~10⁵×, independent of kernel speedups.** One first action needs an exact d = 2 value for each of ~10⁵–10⁶ draw orbits (stabilisers are ~trivial after a discard, 7.3), at ≥ 3 s each (CERT) or ~150 s each (fully exact). That is ≥ 4 days per action on 14 cores. d = 3 stays approximate (race), or would need certified sampling at the top layer.

**Database scope:** at ~3.3 s/opening, all 11.2M canonical Standard openings would take ≈ 430 days on this machine, so solve on demand only. Plasma (32.8M openings) and Painted (194.5M) likewise; d ≥ 3 is approximate only (race).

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
| `cert7_9openings_*` | current CERT run (summary + verbose log) |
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
9. Heavier inner layers for d ≥ 3: no accuracy gain.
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
19. Exhaustive-enumeration scaling beyond 10 workers: the E-cores add little (flattens past 10 workers = P-cores).
21. A global precompiled ZDD/MDD of the win function (rejected on paper, 2026-12-14). Each query would restrict it to (K, deck) and count by cardinality, at O(|DD| · m). The per-call rank DP is already a reduced, instance-restricted MDD of ≤ 290 nodes, with pruning by draws left and chip thresholds, which a global diagram can't do. The only decision-diagram idea that pays here is cross-call node sharing, which is step 12.1 (suffix memo). Its ceiling: the DP is ~46% of Standard exhaustive time, and full reduction cuts expansions 3.4×, so ≤ 1.5× end to end.
20. GPU batching of category DPs: rejected on paper (layers ~22 states, calls come one at a time from V1's branch and bound); see `RESEARCH_4d.md` §6.

---

## 10. Bugs already hit (how they were caught)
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

0. **Painted: keep the cached `P_ie` path for ≥ 10-card final hands** (section 6, per-deck speed). If no pair of suits can both reach exactly 5, the flushes are disjoint and the current formula is exact; that is 97% of calls. Otherwise either keep the `P_dp` fallback, or subtract the pairwise term P(F_s ∩ F_t \ U) = P(F_s ∪ U) + P(F_t ∪ U) − P(U) − P(F_s ∪ F_t ∪ U), using a 2-suit DP. Check that `P_dp1`'s packing (drawn 4 bits, cnt 3 bits) and the `catP` keys hold for 10-card hands. Verify with `validate 800 10` and a Painted CERT golden. Expected: Painted ~250 s → roughly Standard-like times per opening (≥ 10×). It's the largest gain available on any deck that matters (Standard, Painted, Abandoned, Checkered; Plasma is deprioritised).
1. **Cross-call suffix memo for the category DPs** (8, 4, 6). Forward DP down to a cut rank c ≈ 7, then backward integer counts W_c(state, draws left, exact descriptor of ranks ≤ c) from a global memo, computed top-down on a miss. Expected ~40% less DP time (~1.2–1.3× end to end); memo ~1M entries/worker. Bit-exact by the integer-count invariant; the memo must store full keys. Blank canonicalisation (proven) can normalise the descriptor.
2. **Aggregated per-card corrections in `set_state_inc`:** precompute per action and per card x the moves of edges touching only x; fix multi-X edges explicitly. Target 0.54 → ~0.2 s. F stays bit-exact, U a superset.
3. Table-driven flush/run transitions in `P_dp1` (branch removal), partial-direct addressing. ~1.1×.
4. int32 NEON fused zeta for F and U (bit-exact on integers). 0.18 → ~0.05 s.
5. Skip the exhaustive solve of the first-by-p0 incumbent when it isn't the winner (6 of 9 openings). This needs a certified incumbent threshold, e.g. a sampled lower confidence bound, and must keep the final value exact.
6. Better screening for the exhaustive order (racing a top-20 shortlist with betting bounds).
7. More reference data: exact/CERT values for Plasma, Abandoned and Painted openings. 3-discard work stays approximate (race).
8. Checkered/Erratic in C need duplicate-card support (the DP conceptually supports copies via per-rank counts; masks don't).

Expected combined effect of 1 + 2 + 4: roughly 1.25 × 1.15 × 1.05 ≈ 1.5× on exhaustive solves (product of the per-item estimates; to be confirmed by the replay benchmarks B1–B4).
