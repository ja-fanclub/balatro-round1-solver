# Best-arm identification, ranking & selection, and anytime-valid stopping rules for the Balatro solver

Scope: fixed-confidence and ε-good best-arm identification (BAI), ranking & selection (R&S) with common random numbers (CRN), anytime-valid (e-process / betting confidence sequence) stopping, and batched/parallel BAI. Research date: 2026-12-15. Labels used below: **[proven]** = theorem in the cited paper; **[empirical]** = simulation claim by the authors; **[inference]** = my reasoning, not stated in a source.

Solver context (from the task brief): about 16 shortlisted arms, rewards in [0,1], CRN across arms, a known-mean control variate (1.85–2.8x variance cut on paired differences), batches of about 28 pulls over 14 workers. The current stop drops a rival when its mean paired difference + 2.5 SE < 0 and stops at ε = 0.1 pp, with no formal guarantee. At 4 discards it often hits the 5 s cap on near-ties.

---

## Q1. State of the art (2022–2026) for fixed-confidence ε-best-arm identification: Top Two, Track-and-Stop, LUCB; what they gain over SH / successive elimination

### Takeaway
The strongest theory-backed ε-BAI method is EB-TCε (Jourdan, Degenne, Kaufmann, NeurIPS 2023). It is a Top Two sampling rule paired with a GLR/Chernoff-type ε-stopping rule. It is anytime, asymptotically optimal with an adaptive exploration parameter, and the same rule works for fixed confidence or an unknown budget. Top Two methods also have guarantees for bounded (non-parametric) rewards (NeurIPS 2022) and non-asymptotic bounds (TTUCB, 2022).

For a solver that already uses SH, the main lesson is in the stopping rule. The ε-relaxed GLR stop, a certified "leader beats every rival by more than −ε", is what bounds the cost of near-ties. SH itself has a proven ε-good guarantee only in the fixed-budget sense (Zhao et al., ICML 2023), and it has no stopping certificate.

### Cited Findings
- **EB-TCε.** Jourdan, Degenne, Kaufmann, "An ε-Best-Arm Identification Algorithm for Fixed-Confidence and Beyond", arXiv 2305.16041 (May 2023, revised Nov 2023), NeurIPS 2023. The abstract calls it "the first instance of Top Two algorithm analyzed for approximate best arm identification". It is an *anytime* sampling rule usable without modification for fixed-confidence or fixed-budget (budget unknown). **[proven]** The paper bounds expected sample complexity, asymptotically optimal with an adaptive exploration parameter, and bounds the error probability at any time and for any ε, which gives anytime simple-regret bounds. **[empirical]** Simulations show it "performs favorably" against existing algorithms; the abstract gives no numbers. — [arXiv abstract](https://arxiv.org/abs/2305.16041); [NeurIPS 2023 proceedings](https://proceedings.neurips.cc/paper_files/paper/2023/hash/358e4a39b8ace4744fbad77e84a7e757-Abstract.html)
- **Optimality scope.** The slides and poster say the allocation proportions are asymptotically optimal (β-optimal for fixed β) for *Gaussian* ε-BAI. — [NeurIPS slides](https://neurips.cc/media/neurips-2023/Slides/71820.pdf); [poster](https://marcjourdan.github.io/publication/ttebai/posterttebai.pdf)
- **Top Two for bounded rewards.** "Top Two Algorithms Revisited" (Jourdan, Degenne, Baudry, de Heide, Kaufmann; NeurIPS 2022) gives Top Two algorithms for BAI with *bounded* distributions. Before this, fixed-confidence guarantees for Top Two existed only for Gaussian arms with known variance. — [arXiv 2206.05979](https://arxiv.org/abs/2206.05979); [NeurIPS 2022](https://proceedings.neurips.cc/paper_files/paper/2022/hash/ab5f5f22e3e09f4424592ffb06840ab0-Abstract.html)
- **TTUCB.** "Non-Asymptotic Analysis of a UCB-based Top Two Algorithm" (Jourdan & Degenne, 2022) gives the first non-asymptotic expected sample-complexity bound for a Top Two algorithm, valid at any error level δ (not only δ→0), with "competitive empirical performance". — [arXiv 2210.05431](https://ar5iv.labs.arxiv.org/html/2210.05431)
- **Unknown variances.** "Dealing with Unknown Variances in Best-Arm Identification" (Jourdan, Degenne, Kaufmann) either plugs in the empirical variance or adapts the transportation costs (Gaussian setting). — [search summary of Jourdan et al.](https://arxiv.org/abs/2210.05431)
- **Track-and-Stop for all ε-good arms (2022).** It identifies the *set* of ε-good arms with high probability and is asymptotically optimal as δ→0. — [arXiv 2202.06280](https://arxiv.org/abs/2202.06280v1)
- **SH's ε-good guarantee.** Zhao, Stephens, Szepesvári, Jun, "Revisiting Simple Regret: Fast Rates for Returning a Good Arm", ICML 2023 (PMLR 202:42110–42158). **[proven]** SH returns a non-ε-good arm with bounded probability for *any* ε > 0, even though ε is not an input. The bound shrinks as the number of ε-good arms grows (an accelerated (ε,δ)-PAC rate), and it gives optimal simple regret O(√(n/T)). Bracketing SH (BSH) is for the data-poor regime (budget < number of arms). — [PMLR](https://proceedings.mlr.press/v202/zhao23g.html); [arXiv 2210.16913](https://arxiv.org/abs/2210.16913)
- **ε-good guarantees in a tree setting (May 2026).** Li, Nguyen, Jun, "ε-Good Action Identification in Fixed-Budget Monte Carlo Tree Search", arXiv 2605.11324. Depth-2 max-min trees, fixed budget, ε-agnostic. **[proven]** The error probability of missing an ε-good subtree decays as exp(−Θ̃(T/H₂(ε))). With one leaf per subtree it recovers ε-good guarantees for halving-style methods and gives a new one for Successive Rejects. The abstract reports no experimental numbers. — [arXiv 2605.11324](https://arxiv.org/abs/2605.11324)
- **Other 2025–2026 work found:** LinFACT (identify all ε-best arms, linear bandits, Sept 2025) — [arXiv 2510.00073](https://arxiv.org/abs/2510.00073?context=cs). 1-identification lower/upper bounds matching up to polylogs (Li & Cheung, Jan/May 2026), a threshold problem rather than ε-BAI — [arXiv 2601.15620](https://arxiv.org/abs/2601.15620).

### Inferences
- **[inference]** Top Two and Track-and-Stop gain over SH or uniform allocation by sending samples to the arms that determine the stopping statistic (leader and closest challenger). SH spends a fixed share on every surviving arm in each round. With about 16 arms, where most are clearly bad and a few are near-tied, the gain comes mostly from (a) not over-sampling already-separated arms and (b) a principled ε-stop. The solver's CRN design means every pull evaluates *all* surviving arms on the same draw. That makes per-arm allocation (the core of Top Two / Track-and-Stop) partly moot: the cost per draw is roughly proportional to the number of surviving arms. Elimination (shrinking the survivor set) is therefore the lever that matters most, not allocation proportions.
- **[inference]** Because CRN evaluates all survivors per draw, the closest theoretical model is the "simultaneous sampling / dependent arms" model of Saad et al. (Q2), not the classic one-arm-per-round model behind Top Two / Track-and-Stop optimality.
- **[inference]** Near-ties are what ε is for. When the top two arms are exactly tied, any correct ε-stop needs the half-width of the leader-vs-rival interval to fall below ε. That costs about c²·σ_d²/ε² paired samples, where σ_d is the SD of the paired (CV-adjusted) difference and c ≈ 3–4 for anytime-valid bounds with a small δ and about 15 comparisons. Illustration with an *assumed* σ_d = 0.05 and ε = 0.001: about 0.0025·12/1e-6 ≈ 30,000 draws. A 5 s cap at about 60 ms per pull on 14 workers gives roughly 1,100–1,200 draws. **No valid rule can certify ε = 0.1 pp on exact ties at 4 discards unless σ_d ≲ 0.01.** The remedies are a larger ε (scaling ε by 3 cuts the cost by 9), a lower confidence level (1−δ), or treating the time cap as a fixed-budget regime, where SH's ε-good guarantee (Zhao et al.) is the relevant one. The project should measure σ_d on its near-tie cases to settle this.

### Gaps
- No concrete sample-count comparisons (EB-TCε vs LUCB, Track-and-Stop, SH) were extracted; the abstracts say only "favorably". The full papers' tables were not read.
- No 2025–2026 fixed-confidence ε-BAI paper with K-armed, bounded-reward guarantees beyond EB-TCε / TTUCB was found.

---

## Q2. Anytime-valid / e-process / confidence-sequence based BAI with bounded rewards, and paired versions that exploit correlated arms

### Takeaway
Two lines of work fit the solver directly.

1. **Covariance-adaptive BAI** (Saad, Blanchard, Verzelen, NeurIPS 2023). Arms are sampled *simultaneously*, as with CRN, and elimination uses empirical-Bernstein bounds on *paired differences*. Sample complexity scales with Var(X_i − X_j), not Var(X_i) + Var(X_j), with matching lower bounds for Bernoulli arms. This is a formal version of what the solver does now.
2. **Testing-by-betting e-process stopping rules** (PEAK, ICML 2024; Cho et al. 2024; Park et al., Nov 2026). These replace union-bound or z-based stops with nonparametric, anytime-valid tests. Reported savings are up to 85% (PEAK) and at least 50% (Cho et al.) fewer samples than earlier valid stopping rules.

### Cited Findings
- **Covariance Adaptive BAI.** Saad, Blanchard, Verzelen, arXiv 2306.02630 (June 2023, revised Dec 2023), NeurIPS 2023. The setting lets arms be dependent and sampled simultaneously, so the learner can estimate covariance. — [arXiv abstract](https://arxiv.org/abs/2306.02630)
  - **Pairwise-BAI** is successive elimination with pairwise tests on X_i − X_j using empirical Bernstein. For *bounded* rewards, arm i is discarded when some surviving j has μ̂_j − μ̂_i − (3/2)α√(2V̂_ij) − 9α² > 0, with V̂_ij the empirical variance of the difference. Variants: Pairwise-BAI+, and Convex-BAI (tests against convex combinations of the other arms). — [arXiv HTML v2](https://arxiv.org/html/2306.02630v2)
  - **[proven] Upper bound (bounded rewards, Theorem 4.1):** N ≲ log(KΛ/δ)·Σ_{i≠i*} min_{j: μ_j>μ_i} { V_ij/(μ_j−μ_i)² + 1/(μ_j−μ_i) }, with V_ij = Var(X_i − X_j). In the worst case this is only about 2x worse than the independent-arm bound, and it can be much smaller under positive correlation. — [arXiv HTML v2](https://arxiv.org/html/2306.02630v2)
  - **[proven] Lower bound (Bernoulli, Theorem 6.1):** E[N] ≥ (1/8)·log(1/(4δ))·Σ_{i≠i*} max{V_{ii*}/Δ_i², 1/Δ_i}, so Pairwise-BAI is near-optimal for this class. — [arXiv HTML v2](https://arxiv.org/html/2306.02630v2)
  - **[empirical]** Test 1: K = 10 Gaussian arms with correlation ρ ∈ {0, 0.5, 0.7, 0.9}. Test 2: K = 16 arms in clusters with within-cluster correlation 0.99. Pairwise-BAI improves as correlation rises and beats Hoeffding race, LUCB (both given true variances) and variance-adaptive successive elimination. The text gives no numbers (results are in Figure 1 only). Pairwise-BAI+ was worse than Pairwise-BAI. — [arXiv HTML v2](https://arxiv.org/html/2306.02630v2)
- **PEAK.** Cho, Gan, Kallus, "Peeking with PEAK: Sequential, Nonparametric Composite Hypothesis Tests for Means of Multiple Data Streams", arXiv 2402.06122 (Feb 2024, v3 Jun 2024), ICML 2024. It builds on testing-by-betting with "expectation-based averaged capital", averaging across streams to avoid wasteful union bounds. The test is non-asymptotically valid at level α at any stopping time. **[empirical]** "up to an 85% reduction in the number of samples before stopping" vs existing stopping rules for pure-exploration bandits, with lower computational overhead than other betting tests. — [arXiv abstract](https://arxiv.org/abs/2402.06122)
- **Good-arm identification with e-processes.** Cho, Meier, Gan, Kallus, arXiv 2410.15564 (Oct 2024). A nonparametric anytime-valid e-value test paired with a regret-minimizing sampler. **[proven]** The test asymptotically achieves minimax-optimal e-power, and the stopping times are minimax optimal. **[empirical]** At least 50% fewer expected samples across synthetic and real settings. — [arXiv abstract](https://arxiv.org/abs/2410.15564)
- **General e-process stopping framework (Nov 2026).** Park, Hwang, Park, "A General Framework for E-process Stopping Rules in Best-Arm Identification", arXiv 2611.31898 (submitted 24 Nov 2026). The e-process stopping rule uses a different hypothesis structure from the Chernoff/GLR rule, which gives more design flexibility, and recovers the Chernoff rule on several bandit problems. **[proven]** Sufficient conditions for asymptotic optimality of δ-PAC algorithms, splitting the analysis into allocation convergence, e-process efficiency and stochastic behavior. Applied to generalized linear bandits. Not stated in the abstract: bounded rewards, ε-good, correlated arms, empirical numbers. — [arXiv abstract](https://arxiv.org/abs/2611.31898)
- **Betting CS background and 2026 variants.** Waudby-Smith & Ramdas betting CIs/CSs and Orabona & Jun coin-betting CSs for bounded means — [arXiv 2412.02640](https://pdf.arxiv.org/pdf/2412.02640). A 2026 preprint uses Bayesian predictives for bounded-mean CSs, with a BAI case study (LLM evaluation) — [arXiv 2605.07964](https://arxiv.org/html/2605.07964v2). A 2026 paper designs betting strategies for bounded-mean tests under a hard sampling deadline — [arXiv 2603.19551](https://arxiv.org/pdf/2603.19551). Note: 2603.19551 and 2605.07964 were seen only as search snippets, not read.
- **Simulator / control-variate betting note withdrawn.** "Sim-to-Real Betting on the E-Process" (arXiv 2606.24038) combined simulator-based estimates with betting CSs but was withdrawn in v2 (Aug 2026), pending a fuller version. Do not rely on it. — [arXiv abstract](https://arxiv.org/abs/2606.24038)

### Inferences
- **[inference] A drop-in, formally valid replacement for the "+2.5 SE" rule:**
  - For each ordered pair (leader ℓ, rival j), build a betting CS (Waudby-Smith–Ramdas hedged capital, already used in the project's 2-discard mode) on the CRN paired difference D_t = X_ℓ,t − X_j,t ∈ [−1,1]. Rescale it to [0,1] as (D+1)/2.
  - Alternatively use Saad et al.'s empirical-Bernstein pairwise test, which has a closed form and is cheaper. Betting CSs are usually tighter in practice for bounded data.
  - Drop j when the LCB on μ_{j'} − μ_j > 0 for some surviving j'. Stop when the LCB on μ_ℓ − μ_j > −ε for every surviving j.
  - Run each CS at level δ/(K(K−1)), a union over ordered pairs, because the leader is data-dependent. With K = 16 that is δ/240. Betting CSs pay only about log(1/δ) for this, so the cost is mild. PEAK-style averaging is a way to avoid the union bound.
- **[inference] Keeping validity with the control variate:** the corrected observation D_t − β(C_t − E[C]) must be bounded (use the known range of C) and β must be *predictable*, i.e. fixed from earlier batches only. Then the CS stays valid. Estimating β from the same data used for the bet breaks the martingale property.
- **[inference] Keeping validity with conditioning on no immediate win:** this is fine if each draw's conditioning is decided before seeing arm outcomes, and the target is the conditional mean consistently for all arms.
- **[inference]** Saad et al.'s bound V_ij/Δ² + 1/Δ shows exactly why CRN plus CV helps (V_ij falls), and why exact ties still blow up (Δ→0). Only an ε floor (replace Δ by max(Δ, ε)) caps the cost.

### Gaps
- No paper was found that combines ε-good stopping, betting CSs, paired/CRN differences and bounded rewards in one algorithm. The pieces exist separately (Saad et al.: paired + bounded; EB-TCε: ε + GLR; WSR/PEAK: betting).
- The numerical gains in Saad et al. are only in Figure 1 and were not extracted.

---

## Q3. Ranking & selection: KN/KN++, fully sequential procedures with CRN, and 2023–2026 parallel R&S

### Takeaway
The simulation R&S literature has the most mature handling of CRN and indifference zones:

- KN-family fully sequential procedures eliminate on paired-difference variances, so they are CRN-compatible. These details are from background knowledge, not re-verified in this session.
- Wang, Wan & Chen (Operations Research, 2024) is a Bonferroni-free, *always-valid* sequential elimination procedure that is **indifference-zone-flexible**: it uses ε if given but does not need it. It is the closest R&S analogue of what the solver wants.
- Parallel R&S has moved from all-pairwise comparisons (which become costly and need synchronization) to comparisons against an adaptive "standard" (PASS, Operations Research 2024). It uses PGS / good-selection guarantees (Ni, Hunter, Henderson GSP) when many alternatives are within the indifference zone.

### Cited Findings
- **Wang, Wan, Chen, "Bonferroni-Free and Indifference-Zone-Flexible Sequential Elimination Procedures for Ranking and Selection",** Operations Research 72(5):2119–2134, Sept 2024 (DOI 10.1287/opre.2023.2447). Two fully sequential procedures with a guaranteed probability of correct selection. Three features: Bonferroni-free, always-valid sequential tests, and an IZ-flexible formulation ("the indifference-zone parameter is not indispensable but could be helpful if provided"). **[proven]** Statistical validity and asymptotic efficiency under normality, with known and unknown variances. It builds on Frazier's BIZ (which removes Bonferroni) and contrasts with the IZ-free procedures of Fan et al. (2016), which cannot use IZ information even when it is available. — [IDEAS/RePEc](https://ideas.repec.org/a/inm/oropre/v72y2024i5p2119-2134.html); [EconPapers](https://econpapers.repec.org/RePEc:inm:oropre:v:72:y:2024:i:5:p:2119-2134); [newsletter summary](https://academicnewsletter.sufe.edu.cn/info/401815). A later paper describes the same group's IZ-flexible procedures as SPRT-based. — [arXiv 2509.04514](https://arxiv.org/pdf/2509.04514)
- **PASS.** Pei, Nelson, Hunter, "Parallel Adaptive Survivor Selection", Operations Research 72(1):336–354, 2024 (DOI 10.1287/opre.2022.2343). The authors argue that for very many systems on parallel hardware, PCS guarantees and the usual observation-saving tricks serve experimenters poorly. Instead it controls the *expected false elimination rate*, avoiding the multiplicity curse. It eliminates by comparing each system with an adaptive "standard" learned during the run, not by pairwise comparisons. Demonstrated on more than 1.1 million systems. Precursors: WSC 2018 and bi-PASS at WSC 2020. — [EconPapers](https://econpapers.repec.org/RePEc:inm:oropre:v:72:y:2024:i:1:p:336-354); [INFORMS](https://pubsonline.informs.org/doi/10.1287/opre.2022.2343); [WSC 2018](https://www.informs-sim.org/wsc18papers/includes/files/185.pdf)
- **Parallel Paulson procedure.** Zhong, Liu, Luo, Hong, INFORMS J. Computing 34(1):586–606 (2022). Targets the all-pairwise comparison cost and communication overhead of fully sequential procedures in parallel. *Without* CRN, the per-round comparison work falls to about linear in the number of alternatives, and validity is kept. When fewer survivors remain than processors, they suggest sampling all survivors up to the maximum observation count. — [EconPapers](https://econpapers.repec.org/RePEc:inm:orijoc:v:34:y:2022:i:1:p:586-606); [INFORMS](https://pubsonline.informs.org/doi/epdf/10.1287/ijoc.2020.1054)
- **Parallel fully sequential R&S (Operations Research 2015).** Luo, Hong, Nelson, Wu: "vector-filling" and asymptotic parallel procedures for multicore machines. — [INFORMS](https://pubsonline.informs.org/doi/fpi/10.1287/opre.2015.1413)
- **Good Selection Procedure.** Ni, Ciocan, Henderson, Hunter, parallel GSP (2015 arXiv; later OR version), aimed at selecting within the indifference zone with high probability on parallel hardware. — [arXiv 1506.04986](https://arxiv.org/pdf/1506.04986). Probability of good selection (PGS: select an alternative within tolerance δ of the best) vs PCS is argued in Eckman & Henderson's overview and tutorial. — [PGS overview](https://eckman.engr.tamu.edu/wp-content/uploads/sites/233/2020/01/PGS-overview-paper.pdf); [PGS tutorial](https://eckman.engr.tamu.edu/wp-content/uploads/sites/233/2020/01/PGS-tutorial-paper.pdf)
- **CRN-exploiting large-scale parallel R&S (2024 preprint).** "Clustering and conquer", arXiv 2402.02196. Adds correlation-based clustering (correlation can come from CRN) to divide-and-conquer parallel R&S, without needing precise correlation estimates. Publication status not confirmed. — [arXiv 2402.02196](https://arxiv.org/html/2402.02196v6)
- **Fully sequential IZ procedure via Brownian motion exiting a sphere.** arXiv 2104.08784 (efficiency improvements to fully sequential IZ procedures). — [arXiv 2104.08784](https://arxiv.org/pdf/2104.08784)
- **R&S review:** — [arXiv 2008.00249](https://arxiv.org/pdf/2008.00249)

### Inferences
- **[inference]** The solver's current rule is, in structure, a KN-style fully sequential elimination on CRN paired differences with an IZ of ε. Its gap is the boundary:
  - KN uses a triangular continuation region derived from Brownian-motion bounds, valid under normality with a first-stage variance estimate.
  - The solver uses a constant 2.5·SE, which is not valid under repeated looks.
  - For bounded [0,1] values, a betting CS (Q2) is the nonparametric, finite-sample analogue and needs no normality.
- **[inference]** KN's triangular region *closes* at a finite sample size determined by the IZ. That is the R&S counterpart of the ε-stop: at that size the procedure picks the current best, guaranteeing PCS only when the true gap is ≥ ε (and PGS-type guarantees in later work). This gives a natural "forced stop" sample size N_max(ε, δ, σ_d). If N_max exceeds the time budget, the guarantee cannot be met, and that should be reported, not silently capped.
- **[inference]** PASS's "compare to an adaptive standard" idea, and Zhong et al.'s finding that pairwise comparisons are the parallel bottleneck, matter little for K = 16. The cost of 16² comparisons per batch is negligible next to 3–60 ms pulls.

### Gaps
- Specific sample-saving percentages for Wang–Wan–Chen vs KN, and for PASS vs its baselines, were not obtained (INFORMS pages returned 403).
- KN/KN++ details (the triangular region, the CRN-compatible S²_il variance estimator) are stated from background knowledge, not from a source retrieved here.
- No 2025–2026 R&S paper focused on CRN + bounded outputs + anytime validity was found.

---

## Q4. Batched / parallel BAI

### Takeaway
Theory shows that very few rounds of adaptivity are needed for near-optimal fixed-confidence BAI. Tri-BBAI reaches asymptotically optimal sample complexity in 3 batches, and the ICML 2025 work characterizes batch complexity in general. The solver's roughly 28-sample batches are far finer than these papers require, so batching itself costs almost nothing statistically.

### Cited Findings
- **Tri-BBAI and Opt-BBAI.** Jin, Yang, Tang, Xiao, Xu, "Optimal Batched Best Arm Identification", arXiv 2310.14129. **[proven]** Tri-BBAI is the first batched algorithm with *asymptotically optimal* sample complexity, using only 3 batches. Opt-BBAI targets near-optimal sample and batch complexity in the non-asymptotic regime. The authors note that the δ→0 asymptotic results "may give limited practical guidance". — [arXiv 2310.14129](https://arxiv.org/html/2310.14129v2)
- **ICML 2025, "The Batch Complexity of Bandit Pure Exploration".** Asks how many adaptivity rounds are needed for a given learning speed. Gives a general batched algorithm with upper bounds on expected sample and batch complexity; examples include BAI and thresholding bandits. — [ICML 2025 poster](https://icml.cc/virtual/2025/poster/44354)
- **Batched BAI with adaptive grids.** Jin, Zhang, Zhou (ICLR 2025) aim to cut both sample and batch counts, address the log(1/Δ²) barrier, and extend to linear bandits. — per the search result summary; [NSF PAR](https://par.nsf.gov//servlets/purl/10574905). Note: this attribution came from a search snippet, so confirm before citing.
- **Earlier work:** top-k arm identification with batch pulls (Jun, Jamieson, Nowak, Zhu, AISTATS 2016) — [supplement](https://pages.cs.wisc.edu/~jerryzhu/pub/jun16-supp.pdf). Parallel R&S procedures (Q3), including Zhong et al.'s advice to fill survivors to the maximum count when there are fewer survivors than processors — [EconPapers](https://econpapers.repec.org/RePEc:inm:orijoc:v:34:y:2022:i:1:p:586-606).

### Inferences
- **[inference]** Anytime-valid CSs are valid at *any* stopping time, including only at batch boundaries. Checking the stop only after each 28-sample batch is therefore free of validity cost and wastes at most one batch (≤ 28 draws) past the ideal stop.
- **[inference]** Betting CSs need bets to be predictable. With batches, fix the bet λ for all samples in a batch from data before the batch. This is standard and keeps validity.
- **[inference]** Asynchrony (workers finishing out of order) is fine for validity if results are added to the CS in a fixed order, for example by draw index, and the bet for draw t depends only on draws before t in that order.

### Gaps
- No batched-BAI paper specifically treats simultaneous (CRN) sampling of all arms. The batched-BAI results assume one-arm-per-pull models.
- No empirical numbers comparing batched vs fully sequential sample counts were extracted.

---

## Q5. Concrete numbers: sample savings vs uniform allocation or SH

### Takeaway
Hard numbers are scarce in abstracts. The concrete figures found are 85% (PEAK) and at least 50% (Cho et al.) fewer samples than earlier *valid* stopping rules. The other concrete result is theoretical: the covariance-adaptive bound replaces Var(X_i)+Var(X_j) with Var(X_i−X_j), with gains up to about the cluster size for strongly correlated clusters (Saad et al.). No source gave a direct "X% fewer samples than Sequential Halving" figure for fixed-confidence ε-BAI.

### Cited Findings
- PEAK: "up to an 85% reduction in the number of samples before stopping" vs existing pure-exploration stopping rules (ICML 2024). — [arXiv 2402.06122](https://arxiv.org/abs/2402.06122)
- Cho et al. good-arm identification: at least 50% fewer expected samples. — [arXiv 2410.15564](https://arxiv.org/abs/2410.15564)
- Saad et al.: in the worst case at most about 2x the independent-arm bound; under correlation the gain grows with correlation, and theory suggests gains up to about the cluster size in the clustered experiment (K = 16, within-cluster ρ = 0.99). The numbers are in a figure only. — [arXiv HTML v2](https://arxiv.org/html/2306.02630v2)
- EB-TCε: "performs favorably" (no numbers in the abstract). — [arXiv 2305.16041](https://arxiv.org/abs/2305.16041)
- SH: theory-only accelerated ε-good rate that improves with the number of ε-good arms. BSH outperforms existing methods on real-world tasks (abstract-level claim). — [PMLR](https://proceedings.mlr.press/v202/zhao23g.html)

### Inferences
- **[inference]** For this solver, the measured CRN + CV variance reduction (1.85–2.8x on paired differences) is already the Saad et al. effect. A formal procedure would keep that gain and add validity. It would *not* by itself fix the 5 s cap on near-ties: that is set by ε and δ (see Q1, Inferences).
- **[inference]** Options that do change the near-tie cost, in rough order of expected impact:
  1. Accept a larger ε, or a relative ε scaled to the arm's value. Cost scales as 1/ε².
  2. Make the time cap an explicit fixed-budget regime, where returning the empirical leader carries SH-style ε-good error bounds (Zhao et al. 2023) instead of a δ-PAC certificate.
  3. Use a betting CS on paired differences with predictable CV, which is typically tighter than empirical Bernstein for bounded data.
  4. Use the IZ-flexible idea (Wang–Wan–Chen) so that well-separated rivals drop quickly without paying for ε.

### Gaps
- No head-to-head "SH vs EB-TCε vs LUCB vs KN" sample counts with CRN on bounded rewards were found. An in-project simulation on logged paired-difference data would be the fastest way to get them.
- σ_d (SD of the CV-adjusted paired difference) on 4-discard near-tie cases is not known from these sources. It determines whether any valid ε = 0.1 pp stop fits in 5 s.
