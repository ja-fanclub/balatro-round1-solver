# ML-guided EXACT search: learned branching, ordering, pruning and incumbent selection (focus 2023–2026)

Scope note: this covers learned components that sit *inside* an exact or certified search (MILP branch-and-bound, CDCL SAT, game solvers, A*, neural-network verification BaB), where the learned part only changes *order* or *which incumbent is tried first*, never the bound or the proof. Searched December 2026. Several 2026 arXiv items were checked only at abstract level; this is flagged per item.

## 1. Main 2023–2026 results in learning to branch / node selection / primal heuristics, and wall-clock speedups including inference

### Takeaway
Learned branching and node selection in MILP do give real wall-clock gains, but usually 10–50% (not multiples) on narrow, synthetic, same-distribution benchmarks (set cover, combinatorial auctions, facility location, independent set). The clearest 2025–2026 trend is moving away from GPU GNNs toward cheap CPU-only scoring rules: tiny MLPs, or short formulas written by an LLM and tuned on solver feedback. Node-count gains often do not turn into time gains. The largest exact-search speedup found (about 4.3x time) is in game solving, where a network fine-tuned *during* the solve guides proof search.

### Cited Findings
**Surveys and context**
- Scavuzzo, Aardal, Lodi and Yorke-Smith, "Machine learning augmented branch and bound for MILP" (*Mathematical Programming B*, 2024; arXiv Feb 2024) surveys ML for primal heuristics, branching, cutting planes, node selection and solver configuration. It also covers metrics and benchmarks. — [arXiv 2402.05501](https://arxiv.org/abs/2402.05501v1); [Springer](https://link.springer.com/article/10.1007/s10107-024-02130-y)
- Another survey, on simplex initialisation and learning-based B&B (Huang et al., *J. Oper. Res. Soc. China*, 2023/2025), exists. Only its abstract was seen. — [JORSC](https://www.jorsc.shu.edu.cn/EN/10.1007/s40305-023-00493-1)
- Kimiaei (2025) wrote further surveys on ML for exact mixed-integer solvers. — [arXiv 2508.06906](https://arxiv.org/html/2508.06906v1)
- Baseline for scale: SCIP 9.0 (2024) was only about 2% faster than SCIP 8.0 in shifted geometric mean on MILPs. Mature hand-tuned solvers improve slowly, so 10–30% learned gains are meaningful when they hold up. — [SCIP 9.0 report](https://optimization-online.org/wp-content/uploads/2024/02/scipopt-90-2.pdf)

**Learning to branch (variable selection)**
- Gupta et al., "Hybrid Models for Learning to Branch" (NeurIPS 2020; context). The Gasse et al. 2019 GNN depended on a high-end GPU for inference and is "not competitive on CPU-only machines". A hybrid design (GNN once at the root, cheap MLP at every node) gave up to 26% less solver time than the previous state of the art without a GPU. — [arXiv 2006.15212](https://arxiv.org/pdf/2006.15212v1)
- Lookback for Learning to Branch (2022; context). Good guesses of the strong-branching variable do not guarantee faster solves, because running time may be dominated by the rest of the solving process. — [arXiv 2206.14987](https://arxiv.org/pdf/2206.14987v1)
- Learning in spatial branching (2024). The idea that imitating strong branching is desirable "has recently been challenged": on some instances strong-branching scores give no useful information because they are short-sighted local decisions. — [arXiv 2406.03626](https://arxiv.org/pdf/2406.03626)
- Learning to configure separators, L2Sep (Li et al., NeurIPS 2023; cut configuration, not branching). Reported 25–70% relative time improvement over default SCIP across MILP classes. — [NeurIPS 2023](https://proceedings.neurips.cc/paper_files/paper/2023/file/bcdec1c2d60f94a93b6e36f937aa0530-Paper-Conference.pdf)
- SC-MILP, contrastive learning for branching (arXiv Nov 2025). Average MILP solving-time reduction of 12.36%. Abstract-level only. — [arXiv 2511.21107](https://arxiv.org/pdf/2511.21107)
- PPO branching (arXiv Nov 2025). Trains on instances filtered with SCIP's default relpscost rule. — [arXiv 2511.12986](https://arxiv.org/pdf/2511.12986)

**LLM-evolved scoring rules (FunSearch/EoH style) for B&B ordering, 2026**
- LLM4Branch (arXiv 2605.10401, 11 May 2026). DeepSeek-R1 writes a Python branching-score function using at most 10 of 91 node features. Bayesian optimisation then tunes its numeric constants (50 iterations per program, 200 evolutionary iterations, only 8 training instances). Setup: SCIP 8.0, 1-hour limit, 80 test instances per difficulty level. — [arXiv 2605.10401](https://arxiv.org/html/2605.10401v1)
  - Shifted-geometric-mean time versus SCIP default (reliability pseudocost, RPB):
    - Indset medium: 62.45 s vs 146.77 s (2.35x).
    - Setcover medium: 37.64 s vs 53.83 s.
    - Facilities hard: 512 s vs 675 s.
    - NNVerify: 34.5 s vs 66.3 s.
  - It loses on Cauctions hard: 244.6 s vs 221.6 s, with more nodes.
  - Often it uses *more* nodes but less time. Example: Setcover easy, 166 vs 55 nodes but 3.21 s vs 5.67 s. The cheap rule saves time even with a worse tree.
  - Imitation accuracy against strong branching was only 24.7–49.7%.
  - Policies are CPU-only with often fewer than 10 parameters. The paper gives no measured inference time.
  - Discovery cost: about 6–10 hours and about 1.2M tokens (about $0.2) per run.
  - Authors' caveats: possible overfitting from 8 training instances; node count does not always correlate with wall-clock time; no formal guarantees for the discovery process. Exactness itself is kept, because SCIP still proves optimality.
- BiFE (arXiv 2609.36735, 29 Sep 2026). LLM bi-fidelity evolution of CPU-only branching rules: cheap imitation scores pre-screen candidates, and expensive on-instance solving is used only for the elite. The abstract claims it beats SCIP and "even surpass[es] certain GPU-based neural policies". Numbers were not checked (abstract only). — [arXiv 2609.36735](https://arxiv.org/abs/2609.36735)
- Evo-B&B (arXiv 2610.22861, 16 Oct 2026). LLM co-evolution of branching *and* node-selection policies from end-to-end SCIP feedback, with behaviour-aware diversity. The abstract claims only "competitive" performance and generalisation to larger instances. No numbers were checked. — [arXiv 2610.22861](https://arxiv.org/abs/2610.22861)
- Other LLM work on the same theme: MILP-Evo (arXiv 2607.18252, 2026), closed-loop automatic MILP solver design ([arXiv](https://arxiv.org/pdf/2607.18252)); LLM-LNS (ICML 2025), LLM-evolved large-neighbourhood search that beats FunSearch and EoH ([PMLR](https://proceedings.mlr.press/v267/ye25j.html)); EoH (2024), which evolves heuristics as natural-language "thoughts" plus code with fewer LLM queries than FunSearch ([arXiv 2401.02051](https://arxiv.org/pdf/2401.02051)).

**Node selection**
- Reinforcement learning for node selection in B&B (Mattick and Mutschler, arXiv 2023, revised 2024). Learns a probability distribution over nodes with RL. — [arXiv 2310.00112](https://arxiv.org/html/2310.00112v2)
- Learning to select nodes with sufficient tree representation (ICLR 2025). Only the front matter was seen. — [ICLR 2025](https://proceedings.iclr.cc/paper_files/paper/2025/file/82f625a28d822d2748b9f5c4f9a89bb9-Paper-Conference.pdf)
- DeepBound (arXiv 2601.16056, Jan 2026). Pairwise-trained node comparator; the snippet claims less computation time and generalisation to larger instances. Numbers not verified. — [arXiv 2601.16056](https://arxiv.org/html/2601.16056v1)
- Tree-aware contrastive node selection (arXiv 2612.09777, Dec 2026). Content not verified. — [arXiv 2612.09777](https://arxiv.org/pdf/2612.09777)

**Primal heuristics / incumbent finding**
- Predict-and-Search (Han et al., ICLR 2023). A GNN predicts per-variable marginals, then a trust-region search runs around the prediction. Primal-gap improvement of 51.1% for SCIP and 9.9% for Gurobi. This is a primal-gap metric, not time to prove optimality. — [arXiv 2302.05636](https://arxiv.org/pdf/2302.05636)
- ConPaS (Huang et al., ICML 2024). Replaces BCE with a contrastive loss weighted by solution quality; measured by primal gap. — [ConPaS slides](https://vitercik.github.io/ai4algs_25/assets/pdf/8_ConPaS.pdf)
- CoCo-MILP (AAAI 2026, arXiv 2511.09209). Up to 68.12% smaller solution gap than traditional solvers. — [arXiv 2511.09209](https://arxiv.org/html/2511.09209v1)

**SAT**
- NeuroBack (ICLR 2024). A GNN predicts backbone-variable phases *once, offline, on CPU* before solving; Kissat then uses them as initial phases. Results: 5.2% more problems solved on SATCOMP-2022 and 7.4% more on SATCOMP-2023. Faster on 14% of problems, with an average saving of 117 s. It avoids frequent online inference by design. Earlier GNN-in-the-loop SAT methods "either have not made solving more effective, or required substantial GPU resources". — [arXiv 2110.14053](https://arxiv.org/abs/2110.14053); [ICLR 2024](https://iclr.cc/virtual/2024/poster/17641)
- NeuroSelect (DAC 2024). Picks a clause-deletion *policy* per instance with one inference, instead of scoring every learned clause, which would need an inference per clause. Efficient even on CPU; reports gains over Kissat on large industrial benchmarks (exact figure not confirmed). — [NeuroSelect paper](https://www.cse.cuhk.edu.hk/~byu/papers/C228-DAC2024-NeuroSelect.pdf); [slides](https://www.cse.cuhk.edu.hk/~byu/papers/C228-DAC2024-NeuroSelect-slides.pdf)

**Neural-network verification BaB (exact, complete verifiers)**
- Lu and Kumar (ICLR 2020; context). A GNN imitates strong branching in BaB verification and reduces both branches and time compared with the best hand-designed rule. — [arXiv 1912.01329](https://arxiv.org/abs/1912.01329v1)
- Jaeckle, Lu and Kumar (2021; context). Adds a learned GNN bounding component; about 50% fewer branches and less time than several state-of-the-art methods. — [arXiv 2107.12855](https://arxiv.org/abs/2107.12855v1)
- Lookahead branching for NN verification (arXiv 2607.17290, 2026). Non-learned lookahead in Marabou and α,β-CROWN; consistent speedups and up to 57% more instances solved. This is a reminder that a better *hand-crafted* lookahead can match learned rules. Date and venue were only partly checked. — [arXiv 2607.17290](https://arxiv.org/pdf/2607.17290)

### Inferences
- Across MILP, SAT and verification, the gains that survive in wall-clock time come from (a) cheap CPU scorers or (b) one-shot or rare inference (once per instance or once at the root). Per-node GNN calls on CPU usually lose.
- LLM4Branch's pattern (more nodes but less time) shows that ordering-score cost matters as much as ordering quality. For this solver: a learned ordering of the 218 keeps must cost much less than one exact leaf evaluation. That leaf evaluation is about 80% of runtime.
- In every exact-solver paper above, the learned component touches only order or the initial incumbent. Proofs of optimality (bounds, LP duality, UNSAT proofs) are untouched. This matches the Balatro 2-discard design: replacing p0 with a learned score cannot break exactness, because the union, category and see-ahead bounds and the betting test still decide pruning.

### Gaps
- Few 2025–2026 MILP papers report wall-clock time on heterogeneous benchmarks such as MIPLIB with inference included. Most use the four synthetic Ecole classes.
- BiFE, Evo-B&B, DeepBound, tree-aware contrastive node selection and Jolly-MILP (NeurIPS 2026 slides) were seen only at abstract or snippet level. Their numbers are not verified.

## 2. Learned move/action ordering in expectimax, *-minimax, or stochastic DP with exactness preserved

### Takeaway
No 2023–2026 paper was found that specifically learns move ordering for Star1/Star2 expectimax or for exact stochastic DP and reports speedups. The closest evidence is from deterministic or AND/OR exact game solving: learned ordering cut solving time a lot there (4.3x with online fine-tuning in Killall-Go), and correctness came entirely from the proof search. The theory of Star1/Star2 says pruning depends on finding a strong sibling early, so a learned ordering fits the Balatro chance-node setting directly. Effect sizes there have not been measured.

### Cited Findings
- Game Solving with Online Fine-Tuning (Wu et al., NeurIPS 2023). AlphaZero-style heuristics are inaccurate on the out-of-distribution positions a solver must prove. A trainer fine-tunes the network *during* the solve on positions the search produces. On 16 hard 7x7 Killall-Go openings, it searched 21.69% of the nodes and used 23.54% of the computation time of the offline-network solver, a 4.61x average search-space reduction. The gap grew on larger problems. The solver remains exact: the proof search, not the net, certifies the result. — [arXiv 2311.07178](https://arxiv.org/abs/2311.07178v1); [NeurIPS 2023](https://proceedings.nips.cc/paper_files/paper/2023/file/b663eb1512ce6c268e3e56f34c6d2959-Paper-Conference.pdf)
- Monte Carlo Game Solver (Cazenave, 2020; context). Online-learned playout policies used to order moves in exact game solvers greatly improve solving time for multiple games. — [arXiv 2001.05087](https://ar5iv.labs.arxiv.org/html/2001.05087)
- Move Ordering Using Neural Networks (about 2001; context, Lines of Action). Neural ordering improved alpha-beta efficiency by 20–50%. The orderer must score moves at every internal node, which adds cost. — [academia.edu](https://www.academia.edu/93225134/Move_Ordering_Using_Neural_Networks)
- Star1/Star2 background. Star1 prunes chance nodes using theoretical bounds on unevaluated children. Star2 first probes one child and uses it as a guess for its siblings. In the worst case nothing is pruned and the search degenerates to expectimax. Ordering is done by a heuristic "cheaper than the simulation of the action and the evaluation of the resulting state". Because expectations average values, magnitudes matter, not only ranks. — [Carcassonne MCTS/Star paper, arXiv 2112.09697](https://arxiv.org/pdf/2112.09697); [JHU lecture](https://www.cs.jhu.edu/~phi/ai/slides/lecture-game-playing.pdf)
- Learned *admissible* heuristics (Futuhi and Sturtevant, arXiv Sep 2025, ICLR 2026). A Cross-Entropy Admissibility loss enforces admissibility during training, with generalisation bounds that depend on network width and depth. On Rubik's Cube the learned heuristic is *near*-admissible and guides search better than compressed pattern databases. Exactness then needs a fallback or verification step, because learned heuristics typically lose admissibility. — [arXiv 2509.22626](https://arxiv.org/html/2509.22626v1); [ICLR 2026](https://iclr.cc/virtual/2026/poster/10009069)
- A related paper learns "empirically admissible" neural heuristics by RL and bootstrapping (arXiv 2606.04860, 2026). Its formal guarantees are unverified. — [arXiv 2606.04860](https://arxiv.org/pdf/2606.04860)

### Inferences
- **Balatro mapping, safe uses (exactness kept):**
  - (a) Use a learned score to order the 218 keeps at the 2-discard root and to choose the first incumbent.
  - (b) Use it to order the max-heap at the last discard. Ordering there only changes which upper bound gets evaluated exactly first.
  - (c) Use a learned regressor for the *value* of a keep only as a tie-break or ordering key, never as a bound.
- **Unsafe use (exactness lost):** a learned value used to prune directly. It would need the Futuhi-style admissibility training plus a guaranteed fallback, which is unnecessary here because exact bounds already exist.
- **3–4 discard shortlist:** this stage is already not exact. A learned shortlist trades recall for time. The relevant metric is "rank of the true optimum under the model", which the solver can label for free. The 9-hand p0 ranks (1,3,1,1,13,2,2,6,6) show the cases to fix: ranks 13 and 6 are the costly ones.
- **Online fine-tuning:** the Killall-Go result suggests a per-hand variant. After the first few keeps are solved exactly, refit a tiny correction to p0 (for example, a linear model on p0 plus a few features) on those exact values and reorder the rest. It needs no offline distribution match.

### Gaps
- No published measurements of learned ordering in Star1/Star2 or in exact finite-horizon stochastic DP (card-draw problems) were found.
- No results on learned ordering for "maximise probability of reaching a goal set" problems specifically.

## 3. How small/fast can the model be and still help? Tiny models vs GNNs

### Takeaway
The evidence favours tiny models. Hybrid GNN-at-root plus MLP-per-node beat a full GNN on CPU by up to 26%. LLM-written formulas with fewer than 10 parameters beat both default SCIP and a CPU GNN on most benchmarks, with imitation accuracy of only 25–50%. One-shot inference (NeuroBack, NeuroSelect) is the other route that works. No paper reported microsecond-level C inference timings directly.

### Cited Findings
- Gasse-style GNNs are not competitive on CPU-only machines. A hybrid that runs a cheap MLP per node gives up to 26% runtime reduction without a GPU. — [Gupta et al. arXiv 2006.15212](https://arxiv.org/pdf/2006.15212v1)
- LLM4Branch policies: fewer than 10 parameters, simple arithmetic, unused features skipped during extraction, CPU-only. They beat the CPU GNN on most of 12 cells. Example, Indset hard: 1512 s vs GNN-CPU 2824 s vs RPB 2344 s. — [arXiv 2605.10401](https://arxiv.org/html/2605.10401v1)
- BiFE frames CPU-only rules as the goal because "existing neural policies often need GPU inference" (abstract). — [arXiv 2609.36735](https://arxiv.org/abs/2609.36735)
- NeuroBack runs its GNN once offline, CPU-only. NeuroSelect runs one inference per instance and says it is efficient even on CPU. Per-clause evaluation would need an inference for every learned clause. — [NeuroBack](https://arxiv.org/html/2110.14053v7); [NeuroSelect slides](https://www.cse.cuhk.edu.hk/~byu/papers/C228-DAC2024-NeuroSelect-slides.pdf)

### Inferences
- For this solver, a 218-way ordering computed once per decision node is the "one-shot" regime. Even a small MLP (for example 30 features, 32 hidden units, about 1–2k FLOPs per keep, so about 0.3M FLOPs for 218 keeps, well under a millisecond in C) is negligible next to exhaustive incumbent solves.
- At the last-discard heap, the cost budget is set by how many exact leaf DPs are avoided. Only about 2.8 of 218 keeps are evaluated exactly now, so there is little room to gain there. Ordering effort should go to the 2-discard root and the 3–4 discard shortlist.
- Gradient-boosted trees or a linear correction on p0 plus see-ahead-bound features are reasonable first models. LLM-evolved formulas (LLM4Branch, BiFE style) are a cheap, interpretable alternative because exact labels are free.

### Gaps
- No paper reports per-inference latency in microseconds for a C-embedded branching model, or compares GBDT with an MLP for B&B ordering under equal latency.

## 4. Known pitfalls: distribution shift, inference overhead, gains vanishing against strong hand-crafted heuristics

### Takeaway
All three pitfalls are well documented:
- Learned policies trained on one instance family often fail on heterogeneous sets.
- Per-node GPU or GNN inference wipes out gains on CPU.
- Gains shrink or flip against tuned or strong baselines. Node-count wins frequently fail to show up in time, and accurate imitation of an expensive expert does not imply speed.

### Cited Findings
- **Distribution shift.** The baseline GCNN imitation approach "often fails" on heterogeneous test instances, and that work aimed only to *match* relpscost. — [Zarpellon et al., arXiv 2002.05120](https://arxiv.org/pdf/2002.05120v2)
- **Distribution shift.** Distributional MIPLIB (2024) notes that MIPLIB's heterogeneity makes it unsuited to ML, which needs a lot of data from one distribution, and builds per-domain distributions instead. — [arXiv 2406.06954](https://arxiv.org/pdf/2406.06954)
- **Out-of-distribution states inside a solve.** Positions a solver must prove are out of distribution for a pretrained net; online fine-tuning was the fix (4.61x). — [arXiv 2311.07178](https://arxiv.org/abs/2311.07178v1)
- **Strong baselines.** Neural Branching (Nair et al. 2020) compared against "Tuned SCIP", with emphasis parameters grid-searched per dataset, a stronger baseline than default. Many other papers compare only to default. — [arXiv 2012.13349](https://arxiv.org/pdf/2012.13349)
- **Gains vanishing or flipping.** LLM4Branch is slower than RPB and the GNN on Cauctions hard. — [arXiv 2605.10401](https://arxiv.org/html/2605.10401v1)
- **Imitation versus time.** Imitating strong branching well does not ensure speed. — [arXiv 2206.14987](https://arxiv.org/pdf/2206.14987v1)
- **Imitation versus time.** Strong-branching scores are sometimes uninformative. — [arXiv 2406.03626](https://arxiv.org/pdf/2406.03626)
- **Inference overhead.** GNN-in-the-loop SAT methods were either ineffective or needed substantial GPU for frequent inference. — [NeuroBack](https://arxiv.org/html/2110.14053v7)
- **Hand-crafted alternatives.** A non-learned lookahead branching gave consistent verification speedups and up to 57% more instances solved. — [arXiv 2607.17290](https://arxiv.org/pdf/2607.17290)
- **Small training sets.** LLM4Branch trains on 8 instances and flags overfitting risk. — [arXiv 2605.10401](https://arxiv.org/html/2605.10401v1)

### Inferences
- **Distribution shift is mild here.** The deck is fixed (standard 52 cards, or known deck variants) and states can be sampled from real play. The main risk is the shift between 2-discard and 3–4-discard states, and between deck variants (the repo has per-deck win rates). Train per horizon, or include the horizon as a feature.
- **The benchmark to beat is p0 plus the see-ahead bound.** These are already strong hand-crafted ordering keys. Measure in this order:
  1. Rank of the true optimum (the cheapest check).
  2. The number of exhaustive solves needed before certification.
  3. Wall-clock time on the regression set.

  Expect gains to concentrate in the minority of hands where p0 ranks the optimum poorly (the 13th and 6th place cases).
- **A cheap non-ML baseline must be tried first.** The lookahead-branching result suggests ordering by an existing bound before training anything: for example the see-ahead bound, or p0 at one extra draw. This mirrors "lookahead beats learning" in verification.

### Gaps
- No 2023–2026 study was found that cleanly reports a learned exact-search policy *losing* overall to the default after inference is counted. Negative results are mostly per-benchmark cells or qualitative statements.
