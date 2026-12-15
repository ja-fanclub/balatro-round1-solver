# HANDOFF — Balatro round-1 solver (state as of 2026-12-14)

Purpose: let a fresh session continue **without re-deriving, re-testing or re-running anything below**. Every number here was measured; every "don't" was tried and failed. Read sections 0–3 before touching code, and section 9 before trying any new idea.

NOTES.md holds the narrative of earlier rounds. **Where the two conflict, this file wins.**

---

## ROUND 4 UPDATE (2026-12-14, Apple M4 Pro, 14 cores, 24 GB). Read this first; it overrides older numbers below.

**Setup on this Mac:** `python3 -m venv .venv && .venv/bin/pip install numpy python-igraph`, then use `.venv/bin/python` in section 0. Build with `clang -O3 -mcpu=native -w -o v2 v2.c -lm` (arm64: no PEXT, so the loop fallback is used). All section-5 checks pass. Single-core `exactK` takes 6.9 s (was 11.7 s). `decode.py <mask>...` prints Standard cards. `v2_round3_pre_mac.c` is the backup taken before this round.

**New in `v2.c`:**
- `THREADS=n`: `exact_chance` forks n workers, each taking interleaved 256-draw blocks of the lexicographic enumeration; results come back over pipes. Results are bit-identical. `exactK` test action: 7.0 s → 1.1 s (14 workers).
- `CERT=delta` in `exact2`: δ-certified pruning (item 12.1 #5). It runs after the see-ahead bound fails. It samples draws conditional on no immediate win (rejection), then bounds V ≤ p0 + (1 − p0)·UCB using the Maurer–Pontil empirical-Bernstein bound, with looks at 512, 2,048, 8,192 and 32,768 samples (δ split over the 4 looks). Sampling stops early, and the action is solved exhaustively, if the estimate is within 0.2 pts of the incumbent. **The chosen action's value is always exact. Optimality fails with probability ≤ (#cert-pruned actions)·δ.**

**Results (all 9 test openings, Standard, 2 discards): now EXACT.** Files: `results/exact2_openingA_*`, `results/exact2_rest7_*`, `results/exact2_openingB_*` (fully exact), `results/cert2_9openings_*` (CERT = 1e-9).

| Opening | Exact V | Best keep | p0 rank of best | exact s (14 thr) | CERT s |
|---|---|---|---|---|---|
| A 3H 3C 4S 6S 8H 9S JD KD | 0.597131333 | 9S JD KD | 1 | 313 | 12.4 |
| 2H 3C 6H 7D 8H 8D JD QS | 0.596439662 | 8D JD QS | 3 | 462 | 18.4 |
| B 6S 8H TC TD JS QD KS KH | 0.860107617 | TD JS QD KS | 1 | 7 | 3.2 |
| 2D 3H 5D JD QS QC QD KS | 0.866792498 | JD QS QC QD | 1 | 10 | 3.2 |
| 3C 6C 8C 8D 9S JS JH QH | 0.654047088 | 9S JS JH QH | **13** | 336 | 20.2 |
| 3S 6S 9S 9H JH JC QH KD | 0.767441843 | 9H JH QH | 2 | 124 | 11.4 |
| 2S 4C 6D 7H QC KD AS AH | 0.565274613 | 7H AS AH | 2 | 382 | 15.5 |
| 3C 5H 6S 6H 7S QC AH AC | 0.622682046 | QC AH AC | 6 | 261 | 11.5 |
| 4C 6H 8H 9S 9H TC JS JC | 0.655750157 | 9S 9H TC JS JC | 6 | 351 | 13.3 |

- CERT reproduced every exact answer (same keep, same value): **~12 s/opening vs ~250 s exact (~20×).** Of the 961 certified bounds, the 922 with an exact per-action value are all valid (0 violations, minimum slack 0.32 pts).
- `exact2` still orders actions by p0 (the first one becomes the exact incumbent); racing (section 3.9) is not used in this pipeline.

**Corrections to section 7, measured against exact values** (`results/analyze_race_exact.py`, `results/exactK_race_choices.txt`):
- The p0 shortlist is weaker than 7.3 says: **a shortlist of 10 misses 1 of 9 openings** (best at rank 13); a shortlist of 5 misses 3 of 9.
- True regret of the racing configs (pts): C 0.48 mean / 1.55 max; C+COND 0.30 / 1.48; **B and B+COND 0.24 / 1.48** (not 0.08); A 0.38 / 1.48; D 0.24 / 1.48; even the 2,000-sample top-10 reference is 0.08 / 0.40 and optimal in only 6 of 9. Every config's 1.48-pt miss is opening `3C 5H 6S 6H 7S QC AH AC` (picks 6S 6H AH AC, 0.6079).
- Section 7.4's "regret" column was measured against a noisy reference and is ~3× optimistic.

**Round 4b: CERT speedups (all bit-exact on the 9 openings; 9-opening wall time 109 s → 50 s, i.e. 12.1 → 5.6 s/opening):**
- **Pipeline restructured (`exact2_cert`, used whenever `CERT` is set; `CERT_OLD=1` gives the first version).** Solve the top-p0 action exhaustively. Then screen *all* unresolved actions in parallel *over actions* (fork pool, shared-memory work counter; each worker runs catUB(m+5) → see-ahead P_dp(m+5) → certification on one core). Solve the survivor with the highest estimate exhaustively. Rescreen only if the incumbent improved.
- **Certification is now a betting test (Waudby-Smith & Ramdas), not empirical Bernstein.** One test per action, H0: E[V1 | no immediate win] ≥ thr = (best − p0)/(1 − p0). Capital ∏(1 + λᵢ(thr − xᵢ)) with predictable λᵢ = clip(g/(σ̂² + g²), 0, 0.5/(1 − thr)), g = thr − μ̂ (prior pseudo-observation μ = thr, σ² = 0.25). By Ville, stopping at capital ≥ 1/δ errs with probability ≤ δ at *any* stopping time, so it checks after every sample. Phase 1: ≤ `BET_MAXN` = 1,024 samples on one core. Then `bet_deep` continues up to 131,072 in parallel batches, with λ fixed per batch from earlier batches only (still predictable). An action within 0.2 pts of the incumbent stops sampling and is solved exhaustively. **Samples per opening fell ~7×** (e.g. 287k → 42k). `CERT_EB=1` gives the old EB looks.
- **Incremental `set_state` inside the exhaustive enumeration** (`enum_ctx_set`/`set_state_inc`, used only when `DFS_MAX_M == 0` and inside `exact_chance_part`; `NOINC=1` disables it). Per action, a base table holds every edge's (K-part, deck size); per draw, only the edges touching the drawn cards are corrected. F stays exact; U keeps stale contributions (a superset), which only weakens the junk filter, so it stays exact. On arm64 the no-PEXT path also uses byte lookup tables. Test action: 7.0 → 4.6 s single-thread. ASan clean (one overflow from keep-7 actions was found and fixed).
- The exhaustive solves now dominate (~80% of CERT time, mostly keep-3 winners at 4–8 s on 14 workers). Scaling flattens past 10 workers (P-cores). Profile (single thread): set_state ~25%, P_dp + pack/unpack + ht_add ~45%, qsort in V1 ~7%. The **next lever is table-driven DP transitions** (old item 12.1 #3), then a cheaper V1 candidate sort.
- Backups: `v2_round4_cert1.c` (EB, draw-parallel), `v2_round4_cert2.c` (action-parallel EB), `v2_round4_cert3.c` (betting, before incremental set_state). Results: `results/cert{3,4,5,6}_9openings_*`.

**Round 4c: stratified sampling investigated (rejected), DP specialised (adopted). 9 openings CERT: 50 s → 29.4 s (5.6 → 3.27 s/opening), all bit-exact; fully exact opening A 313 s → 153 s (identical orbit and V1 counts).**

*Where CERT time went before 4c (9 openings, 50.3 s wall):* winner exhaustive 26.9 s, non-winner exhaustive 12.4 s (mostly the first-by-p0 incumbent, gap 1.1–1.75 pts, plus near-ties of 0.26–0.65 pts), screening 10.7 s, of which certification sampling was only ~5 s.

*Stratified sampling: measured, not worth it.* `vsample H K n` dumps draws as `X win V1`. 6,000 draws each for 25 actions (the 9 winners plus 16 random CERT-pruned ones) are in `results/strat_samples/`; analysis in `results/stratification_r2.py`, with stratum means fitted on half and R² measured on the other half. Conditional V1 variance has median 0.013. R² explained (median / max): suit totals 0.08 / 0.18; ordered suit counts of X 0.08 / 0.20; rank-multiplicity pattern 0.17 / 0.60; pairs with high/low flag 0.25 / 0.62; suit + pattern 0.26 / 0.79; suit + pairs_hi 0.28 / 0.88; max suit + pattern 0.29 / 0.74. So the median variance cut is ~1.4×. Pruned actions need a median of 113 samples (p90 266), where the bound's range term matters as much as the variance. Valid stratified versions are awkward:
- Exact stratum weights would be needed *conditional on no immediate win* (P(stratum ∩ no win)).
- A predictable stratum-mean control variate is valid under betting but widens the range to [−1, 2].
Ceiling: ≤ ~1.5 s of 50 s. OCBA-style budget allocation targets the same screening slice, so it has the same ceiling. **Don't revisit unless exhaustive solves stop dominating.**

*DP and V1 speedups (exact):*
- **`P_dp1`**: the category DP specialised for ≤ 1 explicitly tracked suit (every cached category: 0–3, 4, 5, 6, 8+s). It uses a 29-bit `u32` state key, a generation-stamped hash table (no clearing) and no 4-suit pack/unpack. The generic `P_dp` is kept for CAT = 0x3f (≥ 10-card hands, see-ahead bound) and tests. `NODP1=1` switches back. **New check `dp1check n`**: `P_dp1` vs generic `P_dp` with shortcuts off, over all 11 category masks, m = 1–10, 8- and 10-card hands. 0 difference on 99,000 tests (Standard, Abandoned, Plasma).
- V1: the full `qsort` was replaced by a max-heap (O(n) build, pop on demand). Naive lazy selection was tried first and was **slower** (3.4 → 4.4 s): the B&B loop visits many keeps.
- `catP`: per-(K, deck) rank/suit profiles cached across the up to 9 consecutive calls from `P_ie`/`catUB`.
- `CATPROF=1` with `exactK` prints calls, misses and DP time per category. **Category 8 (F_s ∪ U) dominates the DP:** 18.5% miss rate versus ≤ 4% for the rest; 1.06 s of DP on the test action after specialisation (was 2.05 s).
- Test action single-thread: 4.6 → 2.7 s (7.0 s at the start of round 4). Opening A's keep-3 winner on 14 workers: 6.5 → 3.1 s.
- Backup before 4c: `v2_round4_pre_dp1.c`. Results: `results/cert7_9openings_*`.

**Round 4d (research only, `v2.c` unchanged):** see `RESEARCH_4d.md`. Key measured facts:
- All DP values are integer subset counts < 2⁵³, so reordering or memoising is bit-exact.
- `P_dp1` is compute-bound, not memory-bound.
- Category-8 blank canonicalisation merges only ~10% of keys.
- Only 29% of category-8 DP node expansions are distinct across calls (≤ 12% below rank 8), so a suffix memo is the top opportunity.
- In `set_state_inc` the per-edge corrections (0.54 s) outweigh the zeta (0.18 s).

**Updated next steps:**
1. CERT is ~3.3 s/opening (≈ 430 days of wall time on this machine for 11.2M openings, so still on-demand only). Remaining profile of the exhaustive enumeration (single thread): `P_dp1` + hashing ~40%, `set_state_inc` ~26%, `catP`/cache ~10%. Next ideas, by expected gain:
   - **Category-8 miss rate (18.5%).** Its key is the full per-rank profile plus suit-s masks. Canonicalise the profile, e.g. ranks that can't take part in any winning FH/quads/straight given (kc, rc) collapse to one value; or decompose P(F_s ∪ U) by the number of suit-s cards drawn so that the cached pieces are shared.
   - **Skip the first-by-p0 incumbent's exhaustive solve when it isn't the winner** (6 of 9 openings): use an exact-threshold-free start, e.g. a sampled lower confidence bound for the incumbent, and solve only the final winner exhaustively.
   - Vectorise the zeta transforms in `set_state_inc` (F as 8×6 doubles per entry).
2. Better screening proxy than p0 (rank 13 above). Candidates: race on a top-20 shortlist with CERT-style bounds as the stopping rule instead of z-tests.
3. Then Plasma, Abandoned and Painted exact/CERT runs for the reference set; 3-discard work.

---

## 0. Quick start

```bash
pip install --break-system-packages numpy python-igraph      # Python side only
cd balatro_r1
python3 test_rules.py && python3 test_symmetry.py             # ~30 s first run (builds cache/edges_*.pkl)
python3 export_problems.py                                    # writes cache/<deck>.prob for C
python3 -c "import rules,hypergraph as hg,symmetry as sy
for f in (rules.standard,rules.plasma,rules.abandoned):
    p=f(); o,g=sy.automorphisms(p); el=sy.closure(g,len(p.types))
    open(f'cache/{p.name}.grp','w').write(f'{len(el)} {len(p.types)}\n'+'\n'.join(' '.join(map(str,e)) for e in el)+'\n')"
gcc -O3 -march=native -o v2 v2.c -lm                          # BMI2 PEXT used if available, loop fallback otherwise
./v2 cache/Standard.prob validate 3000 8                      # must print max |dp-dfs| ~1e-16
./v2 cache/Standard.prob query < results/v1_states4000.txt > /tmp/q.txt   # compare to results/v1_states4000_exact_values.txt (max diff must be 0)
```

The `.grp` files are not produced by `export_problems.py`. Generate them with the snippet above; `exact2` and `exactK` need them.

Hardware used for every timing below: **2 cores, x86 with BMI2, 7 GB RAM**. Timings marked "under contention" had another job on the second core.

---

## 1. Problem recap (minimal)

- **Goal:** maximise P(clear Ante-1 Small Blind with the first and only hand played), using only discards.
- **Policy shape:** play a winner as soon as you hold one; otherwise discard 1–5 cards and draw back to hand size; with no discards left and no winner, you lose.
- **Decks:** Standard (52 cards, hand 8, d = 2–4, target 300), Painted (hand 10, d = 2–3), Abandoned (40 cards, no J/Q/K), Checkered (26 types × 2 copies), Plasma (score ((c+m)/2)², win iff c+m ≥ 49), Erratic (random 52, duplicates).
- d = number of discards: 3 + 1 (Red deck) − 1 (Blue stake or higher).
- **Win = the hand contains a minimal winning set (an "edge").**

### Verified thresholds and corrections to the original handoff
- **9-9-9-3-3 = 292**, not 296. It still loses.
- **Exactly 300 wins:** the game's win check is score ≥ requirement. So 9-9-9-4-4 wins.
- All the other threshold examples in the original handoff were verified correct.

### Win hypergraphs (minimal edges, built by brute force over all ≤5-card multisets)

| Deck | Edges | Breakdown |
|---|---|---|
| Standard / Painted | 6,841 | 3,060 straights (Q/K/A-high only), 1,520 flushes (S ≥ 40), 2,208 FH (S ≥ 35), 40 SF, 13 quads |
| Abandoned | 1,018 | no straight can win |
| Checkered | 4,155 (type multisets) | |
| Plasma | 17,944 | incl. 36 trips (rank ≥ 6), 1,692 two-pairs (S ≥ 27), quads only for ranks 2–5 |

Every card lies in some edge of a fresh deck, so **there are no dead cards at the opening.**

### Symmetry (computed with bliss; no hidden symmetry exists)

| Deck | \|G\| | Group | Exact opening orbits (Burnside) |
|---|---|---|---|
| Standard | 144 | S4 suits × S3 on {T,J,Q} | 11,232,816 |
| Painted | 144 | same | 194,538,058 |
| Plasma | 24 | suits only | 32,819,436 |
| Abandoned | 24 | suits only | 3,395,160 |
| Checkered | 12 | ♠↔♥ × S3 {T,J,Q} | 1,967,231 (multisets) |
| Erratic | 1 | trivial (seeds 1, 2) | |

The original handoff's "raw / \|G\|" estimates are about 2× too low. Use the exact column.

---

## 2. Files

| File | Status | Notes |
|---|---|---|
| `rules.py` | stable | Balatro evaluation, `Problem` defs, `erratic(seed)`. Types sorted by (rank 2..14, suit S, H, C, D). |
| `hypergraph.py` | stable | Brute-force minimal edges, cached to `cache/edges_<name>.pkl`. |
| `symmetry.py` | stable | bliss via igraph, closure, Burnside counts. |
| `test_rules.py`, `test_symmetry.py` | stable | Thresholds, closed-form edge counts, group orders and orbit counts. |
| `draw_equiv.py` | finished experiment | Measured exact draw equivalence (section 7). Don't rerun. |
| `export_problems.py` | stable | Writes `cache/<deck>.prob`. |
| `v1.c` | reference only | First exact last-layer solver (independent-set DFS). Slow (0.49 s/state), kept as ground truth. |
| `v2_round2.c` | backup | `v2.c` as of the end of round 2, before this round's exact speedups. |
| **`v2.c`** | **main solver** | Everything below. ~900 lines, single file, global state, **not thread-safe**. |
| `results/` | data | All experiment outputs (section 8). Reuse, don't recompute. |

### Data conventions
- **Card mask:** u64, bit i = card type index i (the `rules.Problem.types` order). Standard: index = 4·(rank−2) + suit, suit order S, H, C, D. Abandoned has 40 types (ranks 2–10, A), so its indices differ — **never decode Abandoned masks with Standard indexing.** That mistake already produced one false "bug" in this project.
- **`.prob` format:** line 1 `n_types n_edges rule` (rule 0 = target 300, 1 = Plasma); then n_types lines `rank suit chips`; then n_edges lines, one edge mask each.
- **`.grp` format:** line 1 `n_elems n_types`; then one permutation per line (image of each type index).
- **Painted** uses `Standard.prob` with 10-card hands; hand size is always `popcount(H)`.
- **Checkered and Erratic are NOT supported in C** (duplicate cards break single-bit masks). Python handles them.

---

## 3. `v2.c` architecture (what each piece does and the exact invariants)

### 3.1 `P_dp(K, m)` — exact P(K ∪ Y contains an edge), Y uniform m-subset of deck `Rm` (global), `Ncur` = |Rm|

**Rank sweep from A down to 2.** The state struct `St`:
- `drawn` (0..15)
- `grun`: straight run length
- `anyA`: Plasma only, for the wheel straight
- `bt`, `bp`: best trips chip and best pair chip seen so far
- per suit: `cnt` (0..5; 5 = flush resolved and not winning), `sum` (top-k chip sum; **63 = sentinel "will reach 40 for sure"**), `run` (straight-flush run, only tracked at ranks ≤ 9), `hA` (suit holds the ace, for the A-2-3-4-5 straight flush)

The state is packed into a u128 hash key (`pack`/`unpack`), stored in two hash tables (`HA`/`HB`), with the capacity mask `HMASK` sized per call: m ≤ 5 → 2¹⁴, m ≤ 7 → 2¹⁸, else 2²¹.

**Win rules at target 300 (RULE 0):**
- quads → win
- FH: 3t + 2p ≥ 35, checked at the later rank against `bp`/`bt` from earlier ranks
- straight: `grun` reaches 5 at a rank ≥ 8 (so Q-high or better)
- flush: when the 5th card of a suit arrives, win iff sum + chip ≥ 40
- straight flush: `run` = 5 among ranks ≤ 9. Any straight flush with high card ≥ T has top-5 sum ≥ 40, so the flush test already catches it.
- wheel straight flush: at rank 2, `run` ≥ 4 and `hA`

**Win rules for Plasma (RULE 1):** any flush, any straight (including the wheel via `anyA`), trips with chip ≥ 6, any FH, two pair with chip sum ≥ 14 (i.e. S ≥ 27), quads.

**Exact collapses applied after each rank** (all verified):
- a suit that can't reach 5 cards → `cnt = 5`
- flush sum: if sum + need·(next chip) < 40 → dead; if sum + need·2 ≥ 40 → `sum = 63`
- `hA` cleared once the wheel is unreachable: for r > 5 needs fut ≥ 4; for r ≤ 5 needs run ≥ 6 − r and fut ≥ r − 2
- `run` cleared once run + fut < (hA ? 4 : 5)
- `grun` zeroed after rank 8 (RULE 0)
- `bp` zeroed if 3·(next chip) + 2bp < 35; `bt` zeroed if 3bt + 2·(next chip) < 35
- states that can't still draw m cards are dropped

A winning path adds `w · C(cards below r, m − drawn)` and stops.

**`CAT` global bit mask** selects which categories count as a win:
- bits 0–3: flush/straight flush in suit s
- bit 4: rank hands (FH, quads, Plasma trips and two pair)
- bit 5: straights
- **bit 6: test flag** that disables the shortcuts below (used by `catcheck`)

**Shortcuts by mode (all exact):**
- Explicit suits `EXP = CAT & 15` are enumerated card by card.
- Cards of other suits are **counted per rank** (binomial weights) when bit 4 or 5 is on.
- Otherwise they are **lumped into one blank pool** (folded into `Rall`).

`P_dp` with several categories returns **P(union of those categories)**, not the intersection. A bug came from assuming otherwise (section 10).

### 3.2 `P_ie(K, m)` — exact, faster formula for final hands ≤ 9 cards
Two different suits can't both hold 5 cards, so the flush events F_s are disjoint. With U = rank hands or straights:

**P(win) = P(U) + Σ_s [ P(F_s ∪ U) − P(U) ]** — summing only over suits that can still reach 5 cards.

Final hands of ≥ 10 cards (Painted) fall back to the full `P_dp` with `CAT = 0x3f`.

### 3.3 `catP(K, m, which)` — global memo (2²¹ slots, cleared at 70% load)
Each key contains everything the value depends on:

| which | Term | Key |
|---|---|---|
| 0–3 | suit s flush/SF | (kept ranks in s, deck ranks in s, m, #other deck cards). The suit index is not in the key — suits are interchangeable in single-copy decks. |
| 4 | rank hands | per-rank (kept count, deck count), m |
| 5 | straights | per-rank (kept?, deck count), m |
| 6 | U | per-rank counts, m |
| 8+s | F_s ∪ U | suit-s masks + per-rank counts, m (suit index not in key) |

Hit rate is 98–99% inside an exact action enumeration and ~50% on random positions.

### 3.4 `catUB(K, m, stop)`
Σ over categories of `catP`. This is an exact upper bound on P (overlaps get counted twice). It stops early once above `stop`.

### 3.5 `P_dfs(K, m)`
Independent-set counting (the old method). Uses `nrel`/`relA` from `set_state`.
- **Default `DFS_MAX_M = 3`** (counter for m ≤ 3, the rest go through `P_ie`) is fastest on random positions.
- **`exactK`/`exact2` set it to 0** (always `P_ie`), which is fastest inside an exhaustive enumeration: 20.2 s → 12.7 s on the test action.

`P_exact` dispatches between them.

### 3.6 `set_state(H, R)`
- Scans the edge list `EL`/`NEL` (all edges, or the per-action subset set by `exact_chance`).
- Stores each live edge's hand part (`relH`, plus a local 8–10-bit mask `relHl` via **PEXT**) and deck part.
- Builds by subset-sum transform:
  - `F[kl][j]`: number of edges whose hand part ⊆ kl and whose deck part has size j
  - `U[m][kl]`: union of the hand parts usable with m draws
- Returns 1 if H already wins.

### 3.7 `V1(H, R, &bestK)` — exact value with one discard left
1. Enumerate keeps with |K| from hs−5 to hs−1.
2. **Junk-keep dominance (proven at the last discard):** skip a keep that holds a card in no usable edge, when that card could be dropped legally. Test: `kl & ~U[m][kl]`.
3. Union bound per keep from `F` (free). Sort keeps by it, descending.
4. Branch and bound: stop when bound ≤ best; for m ≥ 3, skip the keep if `catUB` ≤ best; otherwise evaluate `P_exact`.
5. `TOPK > 0` = approximate mode (evaluate only the first k keeps).

### 3.8 Exact 2-discard solve: `exact2` / `exactK`
- **`exact_chance`:** enumerates every draw X (all m-subsets of the deck), keeps only canonical ones under **Stab(H) ∩ Stab(K)** of the global group, weights each by orbit size |Stab|/|Stab_X|, and sums V1. It asserts the weights total C(n, m). It filters the edge list to edges inside K ∪ R once per action.
- **`exact2`:**
  1. Order actions by p0 = P(win right after this draw).
  2. Drop actions equivalent under Stab(H) to one already handled.
  3. For every action after the first: prune if `catUB(K, m+5)` ≤ best, else if `P_dp(K, m+5)` (the see-ahead bound) ≤ best; otherwise solve exhaustively.
- Set the environment variable `PROGRESS=1` for progress lines.
- The verbose log does **not** print the keep mask (add it).

### 3.9 Racing solver: `race`
- Shortlist actions by p0 (`proxy_extra = 0`; values > 0 use P(K, m + extra), which was worse).
- Successive halving with common random numbers: n0 → nmax samples; an action is dropped when its paired mean difference to the leader is below −z standard errors.
- `COND=1`: sample only draws that don't win at once and use p0 + (1 − p0)·mean. Unbiased; **requires `proxy_extra = 0`.**
- Recursive for d ≥ 3 (`sample_value` calls `race` at d − 1).
- `RACE_DUMP=1` prints every shortlisted action's mean at the top level.

### 3.10 Older / unused pieces
- `Vd`, `chance`, mode `solve`: the earlier generic solver. Its action bound `P_dp(K, m + 5(d−1))` costs 0.1–0.6 s per action. **Superseded by `race`.**
- `action_ub` / `ub_suit` / `ub_U`, mode `ubK`: the category-split action bound. **Failed** (section 9). Kept only for reference.

---

## 4. Command reference (`./v2 <deck.prob> <mode> ...`)

| Mode | Arguments | What it does |
|---|---|---|
| `validate` | `n hand` | DP vs DFS vs P_ie on random keeps; aborts on mismatch |
| `catcheck` | `n` | fast category DPs vs the same categories with shortcuts off |
| `iecheck` | `n` | prints each I-E term, fast vs slow |
| `finddiff` | `K R m` | lists draws where DP ≠ edge containment (debug) |
| `pk2` | `H K R m` | DP and DFS for one keep (note: `nrel` printed before `set_state` runs — printf argument order) |
| `time_p` | `n` | per-keep time, DP vs DFS, by m |
| `time_ub` | `n extra` | cost of P_dp with m + extra draws |
| `bench_v1` | `n hand removed [topk] [dfsmax]` | V1 on random states, values on stdout, stats on stderr. Env `NOCAT=1` disables catUB. |
| `query` | `[topk]` | stdin "H R" lines → exact V1 and best keep |
| `actions` | `samples topk` | stdin openings → every keep: p0, p+1, p+3, sampled value, timings |
| `race` | `d` then, per depth 2..d: `shortlist n0 nmax proxy_extra z`, then `v1topk` | stdin openings → `H value K seconds samples_used V1_calls`. Env `COND`, `RACE_DUMP`. |
| `evalK` | `H K d n` + inner config + topk | value of one action on n shared draws, with SE |
| `exactK` | `H K` | exact value of one action with 2 discards (needs `.grp`). Env `DFSMAX`, `PROGRESS`. |
| `exact2` | `[v]` | stdin openings → exact value with 2 discards; `v` = per-action log on stderr |
| `ubK` | `H K` | category-split bound vs see-ahead bound (the failed experiment) |
| `solve` | `d s2 s3 s4 sh2 sh3 sh4 topk slack` | old generic solver; superseded |

**Recommended configs:**
- 2 discards ("config B + COND"): `COND=1 ./v2 cache/Standard.prob race 2 5 32 256 0 2 5`
- 3 discards (fast): `race 3 5 16 64 0 2  3 8 32 0 1.5  3`

---

## 5. Validation you must re-run after ANY change to `P_dp`, `catP`, `P_ie`, `V1` or `set_state`

1. `./v2 cache/{Standard,Abandoned,Plasma}.prob validate 3000 8` and `./v2 cache/Standard.prob validate 800 10` (Painted). Max diff must be ≤ ~3e-16.
2. `./v2 cache/<deck>.prob catcheck 1000`: max diff must be 0.
3. V1 regression: `query < results/v1_states4000.txt` vs `results/v1_states4000_exact_values.txt`, max diff must be **0**.
4. Exact action regression: `./v2 cache/Standard.prob exactK 141287546224992 141287546159104` must print `value 0.526102068`.
5. If you touch the hand-evaluation semantics, also check brute force with Python (`rules.evaluate`) on a few states.

Validated totals so far: DP = DFS on ~60,000 random keeps across Standard, Abandoned, Plasma and Painted. V1 is bit-identical to the round-2 code on 4,000 states. The original `v1.c` matched brute force on 12 hand-checked keeps.

---

## 6. Performance history (Standard unless noted)

| Quantity | Round 1 | Round 2 end | Now |
|---|---|---|---|
| P for one keep, 5-card draw | 35 ms (DFS) | 0.5 ms (DP) | cached I-E terms; most are cache hits |
| V1 per random state (5 removed) | 490 ms | 2.4 ms | **0.52–0.56 ms** |
| V1 per draw inside an exact enumeration | — | ~2.4 ms | **0.12 ms** |
| Exact action, keep 4 / draw 4 (98,591 orbits) | — | ~237 s (est.) | **11.7 s** |
| Exact action, keep 3 / draw 5 (\|Stab\| = 2) | — | 260–300 s | **28–73 s** |
| Exact full opening, 2 discards | ~2 days (est.) | — | **45 s (opening B)**; opening A > 20 min (section 8.1) |
| Racing, config B + COND, 9 openings | — | 0.48 s/opening | **0.22 s/opening (same decisions)** |
| V1, Plasma | — | 6.1 ms | 2.5 ms |
| V1, Painted (10-card hand) | — | 38 ms | 7.2 ms |
| V1, Abandoned | — | 0.5 ms | 0.2 ms |

**Where time goes now** (gprof, exact action enumeration):

| Piece | Share |
|---|---|
| `set_state` (before PEXT) | 33% |
| `P_dp` | 21% |
| `pack` | 9% |
| popcount | 7% |
| `catP` + cache lookups | 11% |
| hash adds | 3% |

PEXT then cut set_state's share; total went 14.6 s → 11.7 s.

**Exact keeps evaluated per V1:** 14.8 without catUB → **2.8 with catUB**. catUB calls per V1: 13.9.

---

## 7. Measured facts (don't re-measure)

### 7.1 Exact draw equivalence (`draw_equiv.py`, sampled Standard states)
- **When discards remain after the draw:** essentially none. Twin classes give 1.0×; the local automorphism group is no bigger than the global stabiliser (median 1–2).
- **On the last draw:** m = 1 gives ~40×, m = 2 ~40–60×, m = 3 ~4–8×, m = 4 ~1.1–1.3×, m = 5 1.0×.
- **Twin classes capture all local symmetry. Per-state bliss adds nothing.**

### 7.2 Optimal discard sizes
- **At the last discard** (4,000 exact states): discard 5: 1,548; discard 4: 1,914; **discard 3: 178 (4.9%)**; discard 2: 26; **discard 1: 0**; already winning: 334.
- **At the opening with 2 discards** (9 openings, sampled): the best action discarded 4 (5 openings) or 5 (4 openings).
- **Exact, opening B:** the best is keep TD JS QD KS (discard 4).

### 7.3 Screening proxies for opening actions (9 openings × 218 actions × 200 shared samples)
- p0 (exact P of winning right after this draw, 0.26 ms) is the best proxy.

  | Shortlist | Best action kept |
  |---|---|
  | 1 | 44% |
  | 3–5 | 89% (mean regret 0.05 pts) |
  | 10 | 100% |

- p(m+1) and p(m+3) ranked worse. The see-ahead bound p(m+5) is valid (≥ value everywhere checked) but costs ~0.6 s per action.

### 7.4 Racing accuracy (reference = top-10 actions × 2,000 shared samples with exact V1; the reference itself is noisy by about ±0.3 pts)

| Config (shortlist, samples, z, last-layer top-k) | s/opening | Mean regret | Max regret | Value error (mean, max) |
|---|---|---|---|---|
| C: 3, 16→128, 1.5, top-3 | 0.12 | 0.40 pts | 1.3 | −3.0, 7.1 |
| B: 5, 32→256, 2, top-5 | 0.47 | 0.08 pts | 0.8 | −1.3, 3.6 |
| A: 10, 32→512, 2, top-8 | 1.64 | 0.19 pts | 1.0 | −0.3, 1.7 |
| D: 10, 64→1024, 2.5, exact | 13.2 | 0.08 pts | 0.8 | −0.4, 2.7 |
| C + COND | 0.17 → **0.11 now** | 0.28 pts | 1.3 | −1.0, 3.1 |
| B + COND | 0.48 → **0.22 now** | 0.08 pts | 0.8 | −0.8, 2.5 |

- **Top-k keeps at the last layer** (400 states): k = 3 is 4.2× faster with 0.33 pts mean loss; k = 5 is 2.7× faster with 0.09 pts; k = 8 is 1.9× faster with 0.01 pts. (Timings are relative to the round-2 V1. The current exact V1 is already 4× faster, so top-k now saves less.)
- **3 discards, nested racing:** the fast config takes 3–8 s/opening; the heavy config (8, 16→128, inner B) takes 8–60 s and was **not better**. On the one disagreement, the fast pick scored 0.813 vs 0.793 (SE 0.006) on 400 shared draws. Spend samples on the outer layer, not inner precision. Nested values run ~1 pt high (winner's curse); re-score finalists on fresh draws.
- **Other decks, config B, 2 discards** (round-2 code): Plasma 0.45 s, Abandoned 0.3 s, Painted 0.5–2.4 s per opening.

### 7.5 Opening value range
Exact or near-exact 2-discard values for the 9 test openings are 0.56–0.87 (see `results/reference_top10x2000.txt`). The sampled reference for opening B said 0.853; **exact is 0.860108.** So the 2,000-sample reference is biased by up to ~0.7 pts. Use exact values as the reference from now on.

---

## 8. Saved results (in `results/`)

| File | Contents |
|---|---|
| `openings9.txt` | the 9 test openings (masks), Standard |
| `actions_9openings_200samples.txt` | per opening × keep: `H K m p0 p+1 p+3 value t_p0 t_p1 t_p3 t_samples(ms)` (TOPK 8, CRN seed 777) |
| `actions_2openings_with_seeahead_bound.txt` | same layout but columns 4–6 = p0, p+2, **p+5 (see-ahead bound)**, 300 samples |
| `reference_top10x2000.txt` | `#cand H K m mean alive` lines + summary lines |
| `race_cfg_*.txt` | `H value K seconds samples V1calls` per config |
| `exact2_openingB_*.txt` | full exact solve of opening B |
| `exact2_openingA_partial.txt` | partial exact solve of opening A |
| `v1_states4000*.txt` | regression states and exact V1 values |
| `analyze_shortlist.py`, `analyze_race.py` | analysis scripts (paths may need editing) |

The 9 openings:
- A = 3H 3C 4S 6S 8H 9S JD KD
- 2H 3C 6H 7D 8H 8D JD QS
- B = 6S 8H TC TD JS QD KS KH
- 2D 3H 5D JD QS QC QD KS
- 3C 6C 8C 8D 9S JS JH QH
- 3S 6S 9S 9H JH JC QH KD
- 2S 4C 6D 7H QC KD AS AH
- 3C 5H 6S 6H 7S QC AH AC
- 4C 6H 8H 9S 9H TC JS JC

### 8.1 Exact results so far
- **Opening B (61692943859712): exact V = 0.860107617, best keep TD JS QD KS** (26491358281728). Took 45.1 s: 40 actions solved exhaustively, 21 pruned by catUB(m+5), 157 pruned by the full see-ahead bound; 1,135,937 orbits, 583,017 V1 calls.
- **Opening A (141287546224992): incomplete**, stopped after 29 exhaustive actions (~20 min).
  - Incumbent **0.597131**: the first action in p0 order, a keep-3 with p0 = 0.2330. Most likely 9S JD KD, which the race reference also picked.
  - The next-best values found were 0.569560, 0.564172, 0.552187, …
  - Every remaining unsolved action had lower p0 than those solved, and none of the solved ones beat 0.597. **Not proven optimal**: about 76 actions survived the see-ahead bound.
  - **This opening is the hard case:** many keep-3 actions (1.08M draws, |Stab| = 2) each take 28–73 s, and the see-ahead bound can't prune them even when they're worth only ~0.40–0.45.
- The other 7 openings: exact solves were started and killed before any finished. No results.

---

## 9. Tried and FAILED or REJECTED — do not retry

1. **"Never discard exactly 3" as a hard rule:** false. Discard 3 is optimal in 4.9% of last-discard positions. Discard 1 was never optimal in 4,000 states, but it's unproven; branch and bound already prunes such keeps at near-zero cost, so a rule gains nothing.
2. **Card swap-dominance** (a dominates b if replacing b by a keeps every edge winning). Provably valid at every depth, because both cards are in the hand so the deck is identical. **It almost never applies:** live quads and full houses tie each card to its rank, and flushes tie it to its suit. Not implemented.
3. **"Junk goes first" at ≥ 2 discards:** the coupling proof fails. After the mimic step the two decks differ by one live card, and V isn't provably monotone in that. It holds (proven) only at the last discard, where it's implemented. Keep it a conjecture; using it would be approximate.
4. **Category-split action bound** (`action_ub`): V(K) ≤ Σ_g E_X max_K' P_g. Valid but **looser than the see-ahead bound** (0.843 vs 0.794 for an action worth 0.526), because each category picks its own keep and the 4 suits' maxima add up. Variants that keep a joint flush keep across suits would need full X enumeration, so no gain. Don't revisit.
5. **Per-draw tight bound u(X) = max_K' catUB(K') for pruning actions:** it costs about as much as exact V1 (both are dominated by `set_state` plus cached category terms). No gain.
6. **Local (state-specific) automorphisms beyond the global stabiliser:** none exist (7.1).
7. **Afterstate caching across openings or actions:** impossible. The afterstate is determined by all cards seen, so different openings, or different keeps of one opening, never share an afterstate. Transpositions only appear from depth 2 on, so only with ≥ 3 discards.
8. **Look-ahead proxies p(m+1), p(m+3), p(m+5)** for screening actions: worse than p0, and p(m+5) costs ~0.6 s each.
9. **Heavier inner layers for 3+ discards:** no accuracy gain (7.4).
10. **The hybrid "old counter for small draws" inside exact enumeration:** slower than `P_ie` with caches there (20.2 s vs 12.7 s). Keep `DFS_MAX_M = 0` in exact modes and 3 in sampling modes.
11. **Using the hybrid counter for the racing proxy:** slower (0.67 s vs 0.47 s). Reverted.
12. **A giant fixed hash table** (2²¹ slots for every DP call): cache misses. Fixed with per-call `HMASK`.

---

## 10. Bugs already hit (and how they were caught)

- **Wheel straight flush (A-2-3-4-5 suited):** the run was cleared too early (needs only 4 more cards when holding the ace), and `hA` was cleared too early. Caught by `validate` / `finddiff`. Fixed; the collapse rules in 3.1 are the corrected ones.
- **Union vs intersection:** `P_dp` with several categories returns the union. The first I-E formula subtracted it as an intersection and produced negative probabilities. The correct identity is in 3.2.
- **Python string-slice edits deleted code** (the `Cand` typedef, `P_exact`). When editing `v2.c` programmatically, replace exact snippets with asserts. Never slice between markers.
- **The `printf` argument evaluation order** in `pk2` shows a stale `nrel`. Cosmetic.
- **Analysis mistake:** an Abandoned case was brute-forced with Standard indexing, which looked like a DFS bug. Always use the matching deck's `types`.
- **`rules.py` is ground truth.** Every C rule above was checked against it indirectly, through edges built from `rules.evaluate`.

---

## 11. Open questions and conjectures

- "Junk goes first" for ≥ 2 discards (item 9.3). It could be checked exhaustively on small decks with an exact d = 2 solver, if needed.
- Discard 1 is never optimal at the last discard (0 of 3,666 non-winning states). Unproven.
- Whether opening A's incumbent (0.597131) is optimal: it needs the remaining ~45 actions solved, or a tighter bound.

---

## 12. What to do next, in priority order

### 12.1 Remaining exact (lossless) work — highest value first

1. **Progressive (Star1-style) pruning of weak actions during exhaustive enumeration.**
   - Running bound for an action = [Σ_done w·V1(X) + (C·UB_see-ahead − Σ_done w·c(X))] / C, where c(X) = P(K ∪ X ∪ next 5 cards wins) is the per-draw see-ahead value; its total is known exactly (it is the see-ahead bound).
   - Prune once the bound drops to ≤ incumbent.
   - The catch: c(X) needs a 13-card-hand P, where I-E doesn't apply (two flushes are possible), so it costs about as much as V1 or more. Estimated: weak actions (value ~0.44 vs 0.597) prune after ~13% of draws, a ~2–3× net gain for them; near-ties get slower. **Apply it only to actions whose p0 is far below the incumbent's.** Measure on opening A, the case that matters.
   - A cheaper variant: make c(X) a 13-card I-E with pairwise suit corrections, P = P(U) + Σ_s[P(F_s∪U) − P(U)] − Σ_{s<t}[…]. Derive carefully and validate against the full DP.
2. **Multi-core:** split `exact_chance` enumeration ranges, or actions, across processes. The code uses globals and is not thread-safe, so use `fork` or separate processes with split ranges. Linear speedup.
3. **Table-driven DP transitions:** precompute per-suit sub-state transitions (12-bit code per suit: cnt × sum × run × hA = 2,760 values) and drop pack/unpack. Estimated 1.5–2× on `P_dp` (now ~30% of time).
4. **Incremental `set_state`** across lexicographic draws (consecutive draws differ by one card). `F`/`U` tables would need incremental updates. Estimated ≤ 1.3×.
5. **δ-certified pruning (not strictly lossless, but certified).** For an action far below the incumbent, sample n draws and prune when a Hoeffding or empirical-Bernstein upper confidence bound at δ = 1e-9 is below the incumbent. For a gap of 0.157 that's n ≈ 420 draws (~50 ms) instead of ~60 s. Exhaustive work is then only spent on near-ties. This is the obvious way to make opening A exact-in-practice in minutes. State δ explicitly in any results.

### 12.2 Then approximations (the user said creative approximation ideas exist; none of these is implemented yet)
- Hold the screen fixed (p0 shortlist of 5–10) and use racing + COND; that's already ~0.2 s/opening with ~0.1 pts regret.
- Stratified sampling of draws by "type" (suit counts / paired-rank counts) with exact within-stratum weights: a variance cut on top of COND.
- Learned or table value functions for inner layers at 3+ discards (the "draw profile" idea from the original handoff), trained on exact V1 / near-exact V2 data. Measure the error against exact 2-discard values (cheap now).
- Re-score finalists on fresh draws to remove winner's-curse bias.

### 12.3 Database scope (with current code)
- **Standard, 2 discards:** racing ~0.22 s × 11.2M canonical openings ≈ 29 CPU-days. Exact is not feasible for all openings: hard openings like A take ≥ 20 min each.
- **Plasma, 2 discards:** 32.8M openings, roughly 2–3× Standard's cost per opening.
- **Painted** (194.5M) and **anything with 3+ discards:** solve on demand only.
- **Checkered and Erratic** need a duplicate-card version of the counter in C (the DP already conceptually supports copies via per-rank counts; masks don't).
