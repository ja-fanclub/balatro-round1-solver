# Recent advances in exact model counting, knowledge compilation and exact inference (2023–2026): relevance to Balatro card-draw counting

Scope: can any 2023–2026 advance in #SAT / WMC / knowledge compilation / lifted or circuit-based inference beat or complement the solver's specialised rank-sweep DP? That DP counts m-subsets X of a residual deck R (|R| = n) such that K ∪ X covers at least one edge of a 6,841-edge monotone hypergraph over 52 cards, at microseconds per call and millions of calls per solve.

Research budget note: 15 tool calls, as the researcher brief specifies. Several primary pages (competition results tables, full-paper timing tables) gave only abstracts. Those details are listed under Gaps rather than filled in from memory.

## Q1. Model counting competitions (2023–2025) and top solvers (SharpSAT-TD, d4, Ganak, ExactMC): instance sizes and timings; relevance to tiny repeated queries

### Takeaway
The state of the art in general-purpose exact #SAT is measured on hard instances with a one-hour limit per instance. The best recent counter, Ganak 2 (CAV 2025), solves about 70% of 1,600 competition instances within that hour. None of these tools is designed for, or reports, microsecond-scale latency on tiny repeated queries. Process start-up, CNF encoding of the cardinality constraint, and preprocessing alone are orders of magnitude above the solver's ~µs budget. They are irrelevant as per-call engines.

### Cited Findings
- The Model Counting Competition has run yearly since 2020. The 2021–2023 editions had four tracks: MC, weighted MC (WMC), projected MC (PMC) and projected-weighted MC (PWMC). Seven to nine solvers were submitted per year, "based on quite diverging techniques" — [Fichte & Hecher, "The Model Counting Competitions 2021-2023", arXiv:2504.13842, Jan 2025](https://arxiv.org/abs/2504.13842)
- Techniques used by the entrants: SAT-based search, knowledge compilation, approximate (hashing/sampling) counting, and dynamic programming. 2023 entrants include D4, GANAK, GPMC, sharpSAT-td, ExactMC, DPMC, Alt-DPMC and ApproxMC (in a portfolio) — [arXiv:2504.13842 HTML](https://arxiv.org/html/2504.13842v1)
- MC 2024 was the 5th edition, with tracks MC, WMC, a WMC bonus track, PMC and PWMC. Its solver submissions are archived on Zenodo — [Zenodo MC2024 record](https://zenodo.org/doi/10.5281/zenodo.14249108). MC 2025 was the 6th edition — [mccompetition.org (mirror)](https://scriptagc.wasmer.app/https_mccompetition_org)
- Ganak 2 ("Engineering an Efficient Probabilistic Exact Model Counter", Soos & Meel, CAV 2025, pp. 72–91) adds refined residual-formula processing, a "dual independent set" framework and chronological backtracking. On 1,600 past competition instances it solves 1,121 within one hour, against 1,032 for the prior state of the art (+8.7%) — [Meel publications page](https://www.cs.toronto.edu/~meel/publications/b2hd-SM25a.html); [Springer](https://link.springer.com/chapter/10.1007/978-3-031-98682-6_5)
- "Model Counting in the Wild" (Shaw & Meel, KR 2024) evaluated six counters on 2,262 benchmarks from 11 application domains. Performance "varies significantly across different application domains", and the parameters the community proposed (e.g. treewidth-type measures) correlate only weakly with solver runtime — [arXiv:2408.07059](https://arxiv.org/abs/2408.07059)
- Pseudo-Boolean counting, which natively covers cardinality constraints such as |X| = m: PBCount (Yang & Meel, AAAI 2024) is the first exact PB model counter, built on algebraic decision diagrams (ADDs). It solves 1,513 benchmark instances against 1,013 for the prior state of the art — [AAAI 2024](https://ojs.aaai.org/index.php/AAAI/article/view/28660); [arXiv:2312.12341](https://arxiv.org/abs/2312.12341v2). A top-down PB counter, PBMC (Yang & Lai, June 2025), builds on RoundingSat, GPMC and PBCount — [arXiv:2506.05232](https://export.arxiv.org/pdf/2506.05232)

### Inferences
- The competition tools target instances that take seconds to hours. A Balatro query has n ≤ 52 variables, and a CNF/PB encoding of "≥1 of 6,841 hyperedges ∧ |X| = m" is easy (well under a millisecond of actual search). Even so, per-invocation overhead (parsing, preprocessing, component cache set-up) puts these tools at around 1 ms to 1 s per call. That is 10³–10⁶× slower than the current ~µs DP. With millions of calls per solve, they cannot be used per call.
- The techniques inside them are already present in the solver's DP: component caching corresponds to the memo and suffix memo, and decision on variables corresponds to the rank sweep. PB/ADD counting (PBCount) is in effect a generic version of what the hand-written DP does with a cardinality counter in the state. A generic tool would lose the problem-specific pruning (e.g. the ≤290-state layers).
- The only useful offline role is validation: cross-checking a handful of DP counts with an independent exact counter (Ganak, d4, sharpSAT-td, or PBCount with a native cardinality constraint) as a correctness oracle.

### Gaps
- Per-track winners for MC 2023, 2024 and 2025: the competition report's results sections and mccompetition.org did not come through in the fetched pages. Not reported here to avoid fabrication.
- No source found that reports per-call latency of any #SAT tool on tiny (≤100-variable) instances.

## Q2. Lifted / symmetric WMC and counting with cardinality constraints (WFOMC, C2): any results for card-like domains?

### Takeaway
The theory is strong. FO² and C² (two-variable logic with counting quantifiers) with cardinality constraints are domain-liftable, so counts are polynomial in the domain size. Active 2024–2026 work extends this and makes it practical (Crane2 compiles to C++). But these methods win when the domain is large and uniform. A 52-card deck with a fixed, irregular hypergraph (chip-sum thresholds on flushes and full houses, specific rank windows for straights) is small and irregular. The useful idea is the one the solver already uses: treat interchangeable cards as counts (multiplicities per rank/suit class) rather than individuals.

### Cited Findings
- Malhotra & Serafini (AAAI 2022) give a closed-form, domain-liftable WFOMC formula for FO² extended with cardinality constraints, existential quantifiers and counting quantifiers (C²). Cardinality constraints are handled combinatorially rather than by Lagrange interpolation or DFT — [AAAI-22](https://ojs.aaai.org/index.php/AAAI/article/view/20525/20284); [arXiv:2110.05992](https://arxiv.org/abs/2110.05992v2)
- Tóth & Kuželka (2024) analyse the complexity of WFOMC for C²: polynomial in domain size, with degree depending on the number of "cells" of the formula — [arXiv:2404.12905](https://arxiv.org/html/2404.12905v2)
- 2025–2026 extensions: C² with axioms on two relations, such as linear orders, where some combinations are undecidable (Kuang et al., arXiv:2508.11515) — [arXiv:2508.11515](https://www.arxiv.org/pdf/2508.11515). C² with modulo constraints is domain-liftable, with a state-tracking method that reduces polynomial degree from quadratic to linear in the counting parameters (arXiv:2605.03391, 2026; only the abstract and introduction were seen) — [arXiv:2605.03391](https://arxiv.org/pdf/2605.03391.pdf). Kůla et al. (AAAI) handle C² with cardinality constraints plus unary evidence and binary evidence of bounded treewidth — [AAAI](https://ojs.aaai.org/index.php/AAAI/article/view/38994/42956)
- Lifted *sampling* for symmetric WFOMS with cardinality constraints (Wang, Pu, Wang, Kuželka; revised June 2024) — [arXiv:2308.08828](https://arxiv.org/pdf/2308.08828)
- Crane2 (Kidambi, Singh, Dilkas, Meel; SAT 2025) automatically compiles first-order model-counting sentences into C++ programs with arbitrary-precision arithmetic. It claims scaling to domains "more than 500,000 times larger" than the prior state of the art. No absolute timings appear in the abstract, and cardinality-constraint support is not mentioned there — [arXiv:2502.12278](https://arxiv.org/abs/2502.12278)
- Card decks are the classic motivating example for lifted inference. A 2014 UAI tutorial uses a shuffled deck (e.g. P(card 2 is a given rank | card 1 revealed) = 13/51) to show that the ground graphical model is fully connected, with treewidth growing linearly in the number of cards, while lifted methods stay tractable — [Van den Broeck et al., UAI 2014 tutorial](https://lirias.kuleuven.be/bitstream/123456789/460815/1//tutorial-uai2014.pdf); [Poole/Bacchus/Kisynski, arXiv:1107.4035](https://arxiv.org/html/1107.4035). C-FOVE (Milch et al., AAAI 2008) introduced counting formulas so that interchangeable objects can be treated as a group — [AAAI 2008](https://people.csail.mit.edu/lpk/papers/mzkhk-aaai08.pdf)

### Inferences
- Exchangeability is limited in Balatro's hand query. Suits are symmetric only until K and R break the symmetry: after a few draws and discards, the residual deck has different per-suit counts. Ranks are not exchangeable, because straights depend on rank adjacency and the chip thresholds depend on rank values. What remains is the per-(rank, suit) presence structure, which the rank-sweep DP already exploits by sweeping ranks and carrying aggregate state.
- One lifted-style idea worth checking: canonicalise the query under suit permutation. Sort suits by their (kept-count, residual-count, per-rank pattern) signature before the memo lookup. If the memo key is not already suit-canonical, this could raise the cross-call hit rate (currently only 29% of node expansions are distinct). That is a cheap complement and needs no WFOMC machinery. It is not taken from a cited paper; it is an inference from the symmetric-WFOMC idea.
- WFOMC algorithms cost polynomials in the domain size, with high degree and arbitrary-precision arithmetic. At n ≤ 52 with a 6,841-edge irregular hypergraph, a lifted encoding would need many unary predicates (one per rank, plus chip values), and the cell count grows to match. This brings no asymptotic win and is very likely slower than the specialised DP.

### Gaps
- No paper found that applies WFOMC or C² to poker or Balatro-like hand probabilities, or that gives timings for 52-element domains.
- Crane2's absolute runtimes and cardinality support were not visible in the abstract.

## Q3. Knowledge compilation with fast conditioning and repeated queries (compile once, condition per query)

### Takeaway
Compile-once, query-many on d-DNNF is well established and continues in 2024–2026 work. It gives large speedups over re-running #SAT (up to 8,300× in a feature-model study, 2023), and new libraries do conditioning implicitly via weight propagation (decdnnf_rs, SAT 2026). But each query still costs time linear in circuit size. A global d-DNNF/SDD/OBDD of "K ∪ X covers an edge, with |X| = m" over 52 variables, with a cardinality layer, would likely have 10⁴–10⁶ nodes, so 10–1,000 µs per query at ~1–10 ns/edge. That is not better than the per-call DP, which already prunes instance-specifically. This supports the earlier "global ZDD rejected" decision.

### Cited Findings
- Sundermann et al. compile a formula to d-DNNF once, offline, and then answer each repeated counting query in time linear in the number of d-DNNF nodes. They report being "up to 8,300 times faster (99.99% CPU-time saved)" than repeatedly calling #SAT solvers, cutting runtimes "from days to minutes" — [arXiv:2303.12383, Mar 2023](https://arxiv.org/abs/2303.12383)
- decdnnf_rs (Lagniez & Lonca, SAT 2026 tool paper) is a library for querying d-DNNF: SAT, counting, disjoint model enumeration, direct access and uniform sampling. It handles changing contexts through "implicit conditioning via weight propagation", which avoids modifying the circuit graph, and tracks smoothness dynamically to save memory. No timings appear on the landing page — [LIPIcs SAT 2026](https://drops.dagstuhl.de/entities/document/10.4230/LIPIcs.SAT.2026.38)
- d-DNNF is closed under conditioning, so the conditioned formula stays d-DNNF and inference stays polynomial. A distributed framework for compiling and reasoning with d-DNNF appeared in 2026 — [arXiv:2607.13642](https://arxiv.org/pdf/2607.13642). Panini (2025, Springer) is a compiler framework covering several languages, with conditioning and weighted counting queries, evaluated on 2022–2024 competition instances — [Springer chapter](https://link.springer.com/chapter/10.1007/978-3-031-98682-6_6)
- Conditioning is efficient in the propositional setting, but hard for higher-arity relations in first-order (lifted) knowledge compilation — [Van den Broeck & Davis, AAAI 2012](https://ojs.aaai.org/index.php/AAAI/article/view/8404)

### Inferences
- The per-query cost of conditioning a compiled circuit is Θ(|circuit|), because it is one bottom-up pass with weights set per literal. Here "condition on K" means setting kept cards to true and absent cards to false. "|X| = m" requires either a cardinality-aware circuit (each node carries a polynomial in z, so the cost is |circuit| × m) or a separate counter layer. The current DP touches ≤290 states per layer over about 13 rank layers, i.e. a few thousand expansions at ~25 ns. That is the same order as a polynomial-weighted pass over a small circuit, and the DP only touches the part of the space that is still alive for this K. A global circuit must touch every node, including those already decided by K. So compile-once/condition-per-query can at best tie, and likely loses by 10–100× unless the circuit is tiny.
- The one useful idea from this line is "implicit conditioning via weight propagation": reuse sub-results that depend only on the cards not yet decided. The solver's suffix memo already does this.
- A structured variant that could complement the DP: compile per-K circuits lazily and cache them by canonical K (suit-canonicalised). This is effectively the current memoisation. No evidence was found that a library implementation would beat a hand-tuned C DP.

### Gaps
- No source gives measured per-query (µs) conditioning or counting times for d-DNNF/SDD libraries. The decdnnf_rs and Sundermann et al. full-text tables were not retrieved.
- No 2023–2026 paper found on compiling cardinality-constrained monotone DNFs (k-subset coverage of a hypergraph) specifically.

## Q4. Probabilistic circuit evaluation at scale (2023–2026): GPU/tensorised

### Takeaway
GPU probabilistic-circuit (PC) systems such as PyJuice (ICML 2024) are 1–2 orders of magnitude faster than earlier PC systems. They are optimised for throughput on large circuits (millions of parameters) and large batches, not for microsecond single-query latency. They could only help if the solver batched thousands of independent queries over one fixed circuit. The query structure (a different K per call, plus the cardinality constraint) does not fit that.

### Cited Findings
- PyJuice (Liu, Ahmed, Van den Broeck et al., "Scaling Tractable Probabilistic Circuits: A Systems Perspective", ICML 2024) compiles a PC into a compact block-parallel form that uses tensor cores. It is "1–2 orders of magnitude faster than existing systems (including very recent ones)" at training large PCs and uses 2–5× less GPU memory. Benchmarks ran on an RTX 4090 — [arXiv:2406.00766](https://arxiv.org/pdf/2406.00766); [PMLR v235](https://proceedings.mlr.press/v235/liu24a.html)
- A later kernel paper (arXiv 2610.33647, 2026) on fused log-sum-exp kernels reports about 1.7× forward-pass speedup over PyJuice's default kernels for HCLT inference on MNIST (V100) — [arXiv:2610.33647](https://arxiv.org/pdf/2610.33647). Not independently verified.

### Inferences
- Kernel launch latency (~5–20 µs per launch) plus host–device transfer already exceeds the per-call budget. A GPU is useful only if the outer search is restructured to submit large batches of queries at once, e.g. all discard candidates for a hand in one batch. Even then, the irregular, pruned DP would map poorly to dense tensor layers. Low priority.
- The transferable lesson is CPU-side: a level-by-level, structure-of-arrays layout (PyJuice-style "block" layout) of the DP layers, vectorised with NEON on Apple silicon, could cut the ~25 ns per expansion. This is an engineering idea, not a cited result.

### Gaps
- No µs-latency PC inference benchmarks found. The published numbers are per-epoch training throughput.

## Q5. Approximate counters with guarantees

### Takeaway
Hashing-based (ε, δ) counters such as ApproxMC need many SAT-oracle calls per estimate and are designed for counts too large for exact methods. For a ≤52-variable query whose exact count takes microseconds, they are strictly worse.

### Cited Findings
- ApproxMC is among the 2023 competition entrants (run in a portfolio), and approximate counting through SAT-based sampling is one of the technique families represented — [arXiv:2504.13842 HTML](https://arxiv.org/html/2504.13842v1)
- Approximate WFOMC via hashing with cardinality constraints on groundings (van Bremen & Kuželka) — [arXiv:2001.05263](https://arxiv.org/abs/2001.05263)

### Inferences
- The solver's existing Monte-Carlo layers (control variates, adaptive stop) are a better fit than (ε, δ) hashing counters for any approximate use.

### Gaps
- No per-call timings for ApproxMC on tiny instances were retrieved.

## Q6. Work computing poker or card-game hand probabilities via model counting

### Takeaway
No paper was found that computes poker or Balatro hand probabilities with #SAT, WMC or knowledge compilation. Card decks appear only as teaching examples for lifted inference. Practical poker hand-probability work uses enumeration and lookup tables, outside this literature, and was not researched here.

### Cited Findings
- The deck-of-cards example in lifted-inference tutorials shows that ground models of card problems have treewidth linear in the deck size, motivating counting/lifted representations — [UAI 2014 tutorial](https://lirias.kuleuven.be/bitstream/123456789/460815/1//tutorial-uai2014.pdf); [arXiv:1107.4035](https://arxiv.org/html/1107.4035)
- Beame et al. distinguish grounded inference (lineage Boolean formula → WMC) from lifted inference (exploiting the first-order structure of the query) — [arXiv:1312.4125](https://arxiv.org/pdf/1312.4125)

### Inferences
- **Overall verdict.** No 2023–2026 model-counting or knowledge-compilation advance is likely to beat the specialised rank-sweep DP at microsecond scale. The DP is an instance-restricted, cardinality-aware decision diagram built on the fly, with problem-specific pruning and cross-call memoisation, which is what these frameworks generalise.
- **Complements worth considering:**
  1. Suit-permutation canonicalisation of memo keys, the symmetric-WMC idea applied cheaply.
  2. An independent exact counter (Ganak 2, d4, or PBCount with a native cardinality constraint) as an offline correctness oracle for random queries.
  3. Batching and SoA/SIMD layout of DP layers, borrowed from tensorised-circuit engineering.
- **Rejected for per-call use:**
  - Competition #SAT/WMC tools, because process and preprocessing overhead runs to milliseconds or more.
  - Global d-DNNF/SDD/ZDD with conditioning, because each query is linear in the full circuit size and the earlier rejection stands.
  - WFOMC/C²/Crane2, because the domain is too small and irregular for lifting to pay off.
  - GPU PCs, because launch latency exceeds the per-call budget.
  - ApproxMC, because exact counting is already cheaper.

### Gaps
- No direct literature on poker/card hand probability via model counting. No measured µs-scale numbers for any general tool on 52-variable cardinality-constrained monotone DNF.
