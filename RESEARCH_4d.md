# Round 4d: speeding up exhaustive evaluation (research and experiment plan)

**Update (round 5, 2026-12-14):** #1 (suffix memo, cut 8) and #2 (aggregated corrections) are implemented in `v2.c`; measured results are in `HANDOFF.md` §3.2, §3.6 and §6. The text below is the original plan.

Status at writing: research only. **`v2.c` was not modified** (md5 `02902bfd…` before and after). Measurements come from an instrumented copy, `archive/round4d/v2_exp.c`. Every regression test and the nine exact-opening benchmarks are unchanged.

Reference workload: the handoff's test action (`exactK 141287546224992 141287546159104`, keep 4 / draw 4, 98,591 orbits), single thread, Apple M4 Pro P-core (128 KB L1D, 16 MB L2, 128 B lines). Current time: **2.7 s**.

## 0. Measured profile (what is actually slow)

| Piece | Time (test action) | How measured |
|---|---|---|
| `set_state_inc`: per-edge corrections | 0.54 s | phase timers (`mach_absolute_time`) |
| `set_state_inc`: zeta transforms (F and U) | 0.18 s | phase timers |
| `set_state_inc`: clear, base, setup | 0.03 s | phase timers |
| DP category 8 (F_s ∪ U) | ~1.0 s (133k misses, 38.7M states) | `CATPROF` |
| DP categories 0–6 | ~0.25 s | `CATPROF` |
| Rest (V1 heap and loop, `catP` lookups, `catUB`) | ~0.7 s | difference |

**Facts established this round:**

1. **The DP works on exact integers.** Every DP value is a count of card subsets (weights 1.0 × binomials, summed; divided by C(n, m) only at the end). The largest intermediate value in exhaustive mode is 5.7·10⁵; the worst case over any call (see-ahead m+5) is C(47,10) ≈ 5.2·10⁹. Both are far below 2⁵³, so **every addition is exact and the summation order cannot change the result.** The same holds for the F counts in `set_state` (integers ≤ 6,841). This is what makes most of the ideas below bit-exact, not just tolerance-exact. Guardrail for any implementation: assert max |value| < 2⁵³ in debug builds.
2. **`P_dp1` is not memory-bound.** DP layers are tiny: at most 290 states, and 98% of layers have fewer than 64. Changing the hash-table capacity from 2¹⁰ to 2¹⁴ slots changes the category-8 time by under 8% (1.05 → 0.97 s), so the working set sits in L1/L2. Cost is ≈ 25 ns ≈ 110 cycles per state expansion (~20–40 cycles per transition): **compute- and branch-bound**. Per call: ~290 states over 13 layers.
3. **Category-8 keys are mostly genuinely distinct.** Blank-card canonicalisation (section 1) merges only 9–10% of keys.
4. **Category-8 DP nodes are heavily shared across calls.** Only 29% of the 38.7M node expansions are distinct when a node is identified by (rank, state with draws-left, profile of ranks below). Below rank 8 almost all of them repeat (section 3).
5. Hardware counters (cache, branch misses, IPC) were **not available**: `xctrace` isn't installed (Command Line Tools only) and macOS PMU access needs root. Section 2 says how to get them.

---

## 1. Category-8 state compression (canonical keys)

**Closest established work.** Canonical forms and isomorphism reduction in exact enumeration, e.g. orbit reduction as already used for openings. In poker, suit isomorphism / hand-isomorphism indexing (Waugh's hand indexer for abstraction) collapses strategically identical holdings. Here the relevant equivalence is *irrelevant-card removal*, the same idea as removing "dead" cards in exact equity calculators.

**Equivalence proof (implemented only as an analysis).** The category-8 event is a monotone union of minimal winning sets (edges): flush/straight-flush sets of suit s, quads, full houses with 3t + 2p ≥ 35, and straights 8–Q, 9–K, T–A. Only edges e ⊆ K ∪ deck with |e \ K| ≤ m can complete. A deck card in no such edge is a blank: the event is a function of the drawn non-blank cards. Under a uniform m-subset draw, the joint law of the drawn non-blank cards depends only on the non-blank cards and the *number* of blanks. Hence

- **Rule L1:** a rank in no reachable rank/straight edge has its other-suit deck cards moved to a blank counter, and its kept count dropped. Suit-s cards stay explicit in the suit masks.
- **Rule L2:** a rank whose reachable edges need no deck card at that rank keeps its kept count, and its other-suit deck cards become blanks.

Both preserve P(F_s ∪ U) exactly.

**Measured** (`archive/round4d/canon8.py` on the 133,150 category-8 misses):

| Rule | Classes / raw keys | Max value spread in a class | DP states avoidable |
|---|---|---|---|
| L1 | 0.915 | **0** (bitwise) | 4.0% |
| L1 + L2 | 0.895 | **0** | 5.0% |

**What an expert would also try.** Relabelling equivalences (two profiles with isomorphic reachable-edge hypergraphs). Rank roles here are almost all distinct: different FH thresholds per chip value, and different positions in straight windows. So the available relabellings are few and I expect little beyond L2.

**Perfect hashing / compact tables.** PTHash ([Pibiri & Trani, SIGIR 2021](https://arxiv.org/abs/2104.10402)) reports 2–4× faster lookups than earlier minimal-perfect-hash schemes at the same space. But it needs a *static* key set, and our keys are discovered online. `cache_get` is about 1% of the profile, so faster lookups can't pay off.

**Verdict:** canonicalisation is proven exact, but the gain is ≈ 2% end to end. Worth keeping as a *key-normaliser for the suffix memo* (section 3), where merged keys raise sharing at every layer, not just at the root.
**Risk:** low. The proof is general, and values in a class are integer-identical.
**Benchmark B1** (section 7).

## 2. DP and hash-table memory performance

**Closest established work.** Swiss tables ([Abseil design notes](https://abseil.io/about/design/swisstables)): one metadata byte per slot (control bit + 7 hash bits), probed 16 at a time with SIMD compares, so most probes touch only metadata. F14 (Meta) is similar. Robin Hood and cuckoo hashing bound probe lengths. All of them optimise *memory accesses per probe* for tables larger than cache. Cache-oblivious / blocked DP (Frigo et al.; Chowdhury & Ramachandran) optimises data reuse when DP tables exceed cache.

**Relation to our profile:** none of these targets our bottleneck. Tables are ≤ 290 live entries and fit L1. The capacity sweep shows < 8% sensitivity, and `h1_add` is ~10% of samples. The remaining cost is **per-transition compute and branches**: the `won` tests, the flush/run collapse cascade, and the probe loop. What does fit:

- **Partial-direct addressing:** within a layer, index by the 9-bit flush sub-state (cnt, sum, run, hA) via a per-call remap table plus a tiny probe for the rank part. This removes multiply-hash and key compares. Expected ≤ 10% of DP.
- **Table-driven transitions:** precompute, per rank r, the successor flush sub-state for each (sub-state, present?, left), i.e. the collapse cascade as one lookup. This was the handoff's original "table-driven DP" idea; now that pack/unpack is gone, the remaining win is branch removal. Expected 1.2–1.5× on the DP.
- **SoA layout and prefetching:** not useful at this size. SoA helps only for SIMD over states, and layers average ~22 states.

**Exactness risk:** none for any of these, since integer counts are order-independent. Keys must be bijective with the old state (assert round-trip in a test).
**Getting real counters:** install Xcode and use Instruments → CPU Counters (cycles, instructions, branch mispredicts, L1D misses), or run a `kperf`-based harness with `sudo`. Both need you; I didn't do either.
**Benchmark B2.**

## 3. Decision diagrams and shared state graphs

**Closest established work.**
- BDDs (Bryant 1986).
- **ZDDs** (Minato 1993): BDDs with the zero-suppression rule, aimed at sparse families of sets. Used for combinatorial enumeration, constraint satisfaction and frequent-pattern mining ([overview](https://www.wikipedia.org/wiki/Zero-suppressed_decision_diagram); Minato, STTT 2001).
- **MDDs:** multi-valued variables. Srinivasan, Kam, Malik & Brayton (DAC 1990) introduced them; Kam, Villa, Brayton & Sangiovanni-Vincentelli ([UCB/ERL M96/75](https://www2.eecs.berkeley.edu/Pubs/TechRpts/1996/ERL-96-75.pdf)) developed them further.
- **Decision diagrams as DP:** Bergman, Cire, van Hoeve & Hooker, [*Decision Diagrams for Optimization*](https://www.andrew.cmu.edu/user/vanhoeve/mdd/) (Springer 2016; IJOC 28(1) 2016). Nodes are DP states, and the exact diagram is obtained by *merging equivalent nodes*.

What these optimise is **node sharing**: equal sub-functions are stored once, so the work is proportional to the number of distinct nodes, not paths.

**Our DP already is a layered MDD within one call:** ranks are layers, merged states are nodes, and the forward hash merge is the node merge. The question was whether nodes are shared **across calls**.

**Measured** (node = (rank r, state with drawn replaced by draws-left, exact descriptor of ranks below r); census over all category-8 DPs of the test action):

| Rank layer | Expansions | Distinct |
|---|---|---|
| A | 133k | 100% |
| K | 638k | 91% |
| Q | 1.48M | 74% |
| J | 3.57M | 73% |
| T | 4.39M | 53% |
| 9 | 5.11M | 41% |
| 8 | 5.90M | 27% |
| 7 | 4.66M | 12% |
| 6 | 4.67M | 6.2% |
| 5 | 3.64M | 2.5% |
| 4 | 2.04M | 0.7% |
| 3 and 2 | 2.42M | ≈ 0% |
| **All** | **38.7M** | **29.4%** |

So the full-reduction ceiling is a 3.4× cut in expansions. The practical design is a **hybrid**: forward DP from A down to a cut rank c, then **backward counts** W_c(state, left, suffix) from a global memo, computed top-down on a miss.

- **Cut at c = 7:** forward work is the first 21.3M expansions. At the cut there are 4.66M lookups, 12% of them misses, and ≈ 0.95M distinct deeper nodes to compute once, versus 17.4M expansions today. **≈ 43% fewer expansions**, with a memo of ≈ 1M entries (~16–24 MB per worker, which strains L2: check c = 6 too).
- The suffix descriptor for ranks ≤ 7 is small (per rank: kept count, suit-s kept/deck bit, other-deck count). A dense ranking in the style of PH Evaluator's quinary hash (section 4) could index it directly.
- Applies equally to categories 4 and 6, the rank-only DPs.

**Exactness risk: low.** Backward W is an integer count, and Σ w·W is exact in doubles (fact 1). So results stay **bit-identical**, as long as the descriptor really captures everything below r. The census used a 64-bit hash; the real memo must store full keys (no hash-only equality).
**Dominance filtering:** no dominance between DP states is valid for *probabilities* (we need exact counts, not bounds). The only safe filtering is the collapse rules already in place (dead suits, dead pairs/trips). L1/L2 from section 1 can be applied to the suffix descriptor.
**ZDD library vs hand-rolled memo:** a general ZDD/MDD package adds a unique table and apply-cache overhead per node. Our layers are already merged and the useful sharing is a single suffix function, so a hand-rolled suffix memo is the right shape.
**Benchmark B3.**

## 4. Poker-specific lookup methods (PH Evaluator)

[Henry Lee's PH Evaluator](https://github.com/HenryRLee/PokerHandEvaluator) (algorithm documentation in the repo's `Documentation/Algorithm.md`):
- It handles flushes separately: count suits first, then look up the suited ranks as a 13-bit binary with a direct table.
- For the non-flush case it encodes the rank multiset as a **restricted quinary** (13 digits, 0–4, summing to the hand size). It maps that to a dense index with a DP-computed combinatorial ranking (`HashNQuinaryKSum`), which is a perfect hash, and then does one table lookup.
- Reported footprint: about 100 KB for 7-card evaluation.
- It optimises *evaluation of a fixed hand*: brute-force combination enumeration becomes a single table lookup.

**Relation to us:** we never evaluate single hands in the hot path; we need *probabilities over draws*. A conventional evaluator can't replace Balatro scoring: 300-chip threshold, chip-dependent full-house rule, flush sum ≥ 40, Q-high+ straights, Plasma rules. Two transferable ideas:

1. **Combinatorial ranking of bounded-count rank vectors** (restricted quinary → dense index). This is the natural way to give the section-3 suffix memo a *direct-addressed* table instead of a hash for low ranks. For example, ranks 2–7 with per-rank (kept 0–4, deck 0–4) under small totals give a small dense index space. Exact by construction (it's a bijection).
2. **Flush-first split.** The I-E formula already does this.

Using it for `catP` keys themselves isn't worth it: lookups are ~1% of time.
**Risk:** none if the ranking is a proven bijection (test exhaustively over the domain).
**Benchmark:** part of B3 (dense vs hashed suffix memo).

## 5. Zeta transforms and `set_state_inc`

**Closest established work.** Yates' algorithm / the fast zeta-Möbius transform. Björklund, Husfeldt, Kaski & Koivisto, ["Fourier meets Möbius: fast subset convolution"](https://arxiv.org/abs/cs/0611101) (STOC 2007) use ranked zeta transforms at O(n²2ⁿ). Ours is the plain O(n2ⁿ) zeta with n = 8–10. Stoian ([arXiv:2404.18522](https://arxiv.org/abs/2404.18522)) points out the numerical problems with alternating sums in floating point. That doesn't apply here: we only use the additive zeta, on integers.

**Measured:** zeta is 0.18 s; **the per-edge corrections are 0.54 s**, so they matter more. Plan:

- **Zeta:** store F as `int32[256][8]` (6 used + 2 pad), and U as `int32[256][8]`. Fuse F and U into one pass per bit, NEON 4-lane adds/ORs; for each bit b the pairs (k, k ^ 1<<b) are contiguous blocks. Convert to double only when V1 reads F (or keep V1 on integers). **Bit-exact:** integer adds of the same counts. Expected 0.18 → ~0.05 s.
- **Corrections (bigger):** most touched edges contain exactly one drawn card x. Their move (K-part, j0) → (K-part ∪ x, j0 − 1) depends only on x, so precompute per action and card x an aggregated delta table over (K-local mask, j), with 2^|K| × 6 entries. Per draw: apply 5 aggregated tables, then explicitly fix only edges with ≥ 2 drawn cards (per-pair edge lists).
  - F stays an exact integer count.
  - U receives extra bits, which is still a superset (still exact, as already argued for `set_state_inc`).
  - Expected 0.54 → ~0.15–0.2 s.

**Risk:** low for F (integers, compare tables bitwise against the current code). For U, check superset-ness and that V1 values are unchanged.
**Benchmark B4.**

## 6. GPU / batched state expansion

**Closest established work.**
- GPU hash tables: [WarpCore](https://arxiv.org/abs/2009.07914) (Jünger et al., HiPC 2020) reports up to 1.6 billion inserts and 4.3 billion retrievals per second on one GV100, ahead of cuDPP, SlabHash and RAPIDS cuDF. SlabHash (Ashkiani et al.) and cuDPP (Alcantara et al.) are earlier designs.
- Batched layer-synchronous BFS/DP on GPUs gets its speed from *large* frontiers.

**Relation to us:**
- Category-8 DPs average ~290 states over 13 layers, ~22 states per layer. A single call is far too small to use a GPU, so batching across calls is required.
- But the calls come from V1's branch-and-bound, which decides sequentially which keeps to evaluate. Batching would mean speculatively evaluating terms for many keeps or draws, i.e. more total work (V1 evaluates ~2.8 keeps exactly out of ~100+ candidates).
- Unified memory on Apple Silicon removes copy cost, but each batch still needs a dispatch and sync (tens of µs). Per-problem dedup could live in threadgroup memory (290 × 12 B fits), so hashing isn't the obstacle; **the dependency structure is**.
- Total DP work after section 3 would be ~0.6 s per test action on one CPU core. The maximum possible GPU gain is small relative to the engineering (Metal kernels, a second implementation to keep bit-exact).

**Verdict:** not recommended now. Revisit only if a future design enumerates independent subproblems in bulk (e.g. a full opening table).
**Risk:** moderate (two implementations of the rules).
**Benchmark:** a paper estimate only. If revisited, replay the B1 dump through a Metal kernel and time it against `P_dp1` on the same 133k problems.

---

## 7. Isolated benchmarks (proposed; built on dumps, not on `v2.c`)

| Id | Harness | Inputs | Pass criterion | Metric |
|---|---|---|---|---|
| B1 | `dp1replay`: rebuild (K, deck) from dumped category-8 keys, run `P_dp1` variants | `archive/round4d/cat8_misses_testaction.txt` (133,150 subproblems with exact values); add dumps from opening A's keep-3 winner and a Plasma action | every value **bitwise equal** to the dump | ns per subproblem, states per subproblem |
| B2 | same replay: partial-direct addressing, table-driven transitions | B1 | bitwise equal | ns/state; IPC and branch-miss rate if counters become available |
| B3 | suffix memo (cut c ∈ {6, 7, 8}; hashed vs dense ranking; with and without L1/L2 normalisation) | B1 replay in original call order (memo warm-up matters) | bitwise equal | total time, memo size, hit rate |
| B4 | `setstate_replay`: replay one action's draws through current vs aggregated-delta + int32 NEON zeta | draws of the test action and the keep-3 winner | F tables bitwise equal, U ⊇ current, V1 values equal | µs per draw |
| E2E | after any adoption into `v2.c` | the handoff's section-5 suite + `dp1check` + 9 openings with CERT + fully exact opening A | everything identical (V1 regression max diff 0; 9 openings same keep and value; opening A orbit and V1 counts identical) | wall time |

## 8. Ranking

Baseline: test action 2.7 s single thread; 9 openings with CERT 29.4 s.

| Rank | Opportunity | Expected gain on exhaustive time | Effort | Exactness risk | Evidence |
|---|---|---|---|---|---|
| 1 | **Suffix memo at a rank cut (section 3)**, categories 8, 4, 6 | DP ≈ −40%, i.e. ~1.2–1.3× end to end | medium (top-down backward DP + memo) | low: integer counts, full-key memo | census: 29% distinct overall, ≤ 12% below rank 8 |
| 2 | **Aggregated per-card corrections in `set_state_inc` (section 5)** | −0.3 to −0.4 s, ~1.15× | low–medium | low: F bitwise, U superset | phase timers: corrections 0.54 s |
| 3 | Table-driven flush/run transitions + partial-direct addressing (section 2) | DP 1.2–1.5×, ~1.1× end to end (less after #1) | medium | none (integer) | compute-bound: no table-size sensitivity |
| 4 | int32 NEON fused zeta (section 5) | −0.12 s, ~1.05× | low | none | phase timers: zeta 0.18 s |
| 5 | Blank canonicalisation L1/L2 (section 1), standalone | ~1.02× (more as a suffix-memo normaliser) | low | low (proved) | 9–10% key merge, 5% states |
| 6 | Dense quinary-style ranking for memo keys (section 4) | only as part of #1, ≤ 10% of the memo cost | low | none (bijection) | `cache_get` is ~1% today |
| 7 | Swiss / cuckoo / Robin Hood tables (section 2) | ≈ 0 | low | none | tables fit L1; < 8% sensitivity |
| 8 | GPU batching (section 6) | negative to small | high | moderate | 22 states per layer; B&B dependency |

Items 1 + 2 + 4 together plausibly give **~1.5–1.7×** on the exhaustive solves (test action ~2.7 → ~1.7 s). With CERT that's roughly 3.3 → ~2.2 s per opening. This is an estimate to be confirmed by B3/B4 before anything touches `v2.c`.

## 9. Proposed order of work

1. Build the B1 replay harness (reused by B2 and B3), with dumps from three workloads (test action, opening A keep-3 winner, one Plasma action).
2. B3 suffix-memo prototype: pick the cut rank and memo layout by measurement. Adopt only if ≥ 25% faster on the DP replay with all values bitwise equal.
3. B4 corrections + zeta prototype.
4. Port the winners into `v2.c` one at a time, each followed by the full E2E suite. Backup before each port.
5. B2 (table-driven transitions) last, since #1 shrinks its share.

## Files

- `archive/round4d/v2_exp.c`: instrumented copy. Env: `DUMP8=file` dumps category-8 misses; `SUFCENSUS=1` runs the node census; `H1BITS=n` sets the table size; `MAXABS=1` reports the largest count; prints phase timers.
- `archive/round4d/canon8.py`: canonicalisation analysis.
- `archive/round4d/cat8_misses_testaction.txt`: 133,150 category-8 subproblems with exact values and state counts (B1 input).
- `archive/round4d/v2c_md5_at_start.txt`: `v2.c` checksum (unchanged).


## Round 6: literature review (papers ≤ 20 years old) and what came of it (2026-12-14)

Measured outcomes are in HANDOFF (3.9, 7.4, 9.9, 9.26–28).

| Idea (source) | Target | Outcome |
|---|---|---|
| Information relaxation with penalties (Brown, Smith & Sun, Oper. Res. 2010) | tighter upper bounds: CERT screening, brackets for d ≥ 3 | **rejected**: valid but 12–23 pts loose at d = 2; cheap penalties can't remove the max-over-200-keeps luck |
| Star1/Star2 chance-node cutoffs (Ballard 1983; Hauk, Buro & Schaeffer 2004–06; Veness & Blair 2007) | non-winner exhaustive solves (21% of CERT) | **rejected on arithmetic**: ≤ ~0.6% overall (near-ties) |
| Fixed-budget Sequential Halving (Karnin, Koren & Somekh 2013; SHVar/SHAdaVar, Lalitha et al. 2023) | sample allocation at 5 s | **kept** (`RACE_SH`), with shortlist 16. The variance-adaptive version breaks common random numbers; not tried |
| Unbiased MLMC for nested expectations (Blanchet & Glynn 2015; Wang & Wang 2023; Syed & Wang 2023) | unbiased values of *optimal* d ≥ 3 play | not implemented: improves value accuracy, not speed or picks. The re-score (unbiased value of the played policy) covers the practical need |
| Hindsight optimisation / clairvoyant proxies (Bjarnason, Fern & Tadepalli 2009) | shortlist proxy | already used (see-ahead bound). Re-tested as the **d ≥ 3 top shortlist ranking P(K, m+5): kept** |
| Yahtzee keeper-sharing DP (Glenn 2006; Pawlewicz 2011) | sharing across keeps | not applicable: afterstates never repeat across keeps (HANDOFF 7.3) |
| Global decision diagrams (Minato; Bergman et al.) | exact counting | rejected earlier (HANDOFF 9.21); suffix memo is the useful part |
