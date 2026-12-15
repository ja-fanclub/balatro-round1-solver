# ML-assisted variance reduction for Monte Carlo (2023–2026), and whether it applies to the Balatro round-1 solver

Scope: PPI / PPI++ / active and stratified PPI; neural and learned control variates; multifidelity and ACV advances; control variates in ranking and selection and best-arm identification (BAI); near-tie limits. Searched December 2026. About 15 searches and fetches, so this is not exhaustive. Several numbers are only available in figures or behind paywalls; those are listed as gaps.

## Q1. PPI, PPI++, active PPI, stratified PPI: guarantees, gains, and whether they apply to selection

### Takeaway
For a mean, PPI++ is algebraically a control-variate estimator whose control has an estimated mean, using a large cheap-only pool. That is the same structure as the multifidelity/ACV estimator the solver already tried and rejected, so it is not a new lever. The genuinely different ideas are (a) active sampling: pay for the expensive evaluation only on draws where the cheap predictor is uncertain, with inverse-probability weights; (b) stratifying on prediction quality; and (c) finite-sample results showing PPI++ can be worse than classical when n is small or the correlation is weak. Ranking versions exist (rank-sets for LLMs), but they give coverage of ranks, not faster sequential selection.

### Cited Findings
- PPI++ (Angelopoulos, Duchi, Zrnic; arXiv v1 2 Nov 2023, v2 26 Mar 2024). The abstract says its intervals "always improve on classical intervals using only the labeled data"; code is in ppi_py. — [arXiv 2311.01453](https://arxiv.org/abs/2311.01453v2)
- PPI++ mean estimator: θ̂_λ = (1/n)ΣY_i + λ[(1/N)Σf(X̃_i) − (1/n)Σf(X_i)]. λ=1 is PPI and λ=0 is classical. The optimal λ⋆ = Cov(Y,f)/[(1+n/N)·Var(f)]. The paper calls the rectifier "an analog of a control variate", and notes that AIPW corresponds to λ = 1/(1+r). — [PPI++ HTML](https://arxiv.org/html/2311.01453v2)
- PPI++ reports no headline effective-sample-size numbers in the text, only figures. Tuned PPI is "essentially never worse" than either baseline; on census regression PPI++ is visually indistinguishable from PPI. Finite-sample bias of the plug-in λ̂ is not analysed, and cross-fitting is not discussed. — [PPI++ HTML](https://arxiv.org/html/2311.01453v2)
- "No Free Lunch: Non-Asymptotic Analysis of PPI" (Mani, Xu, Lipton, Oberst; v1 26 May 2025, v2 24 Jun 2026) finds that PPI++ can have provably worse finite-sample error than labels alone. It only helps when the correlation exceeds a threshold that depends on n; in the Gaussian case that threshold is about 1/√(n−2). — [arXiv 2505.20178](https://arxiv.org/abs/2505.20178v1)
- A search summary states that PPI++ without sample splitting is biased in finite samples. — [arXiv 2505.20178 (search snippet)](https://arxiv.org/pdf/2505.20178v1). This is not verified in the fetched abstract.
- Active Statistical Inference (Zrnic & Candès; v1 5 Mar 2024, v3 7 Apr 2026) uses the model to "prioritize the collection of labels for data points where the model exhibits uncertainty". It gives valid confidence intervals and tests for any black-box model and claims "far fewer samples" than non-adaptive labelling. No percentage is given in the abstract. — [arXiv 2403.03208](https://arxiv.org/abs/2403.03208)
- Stratified PPI (Fisch et al., 2024) gives substantially tighter intervals with suitable stratification and allocation. The gain is largest when predictor quality varies across strata. — [arXiv 2406.04291](https://arxiv.org/abs/2406.04291v2)
- Follow-ups listed in a 2026 preprint: Robust Active Statistical Inference (Li et al., 2025), and "Active Multiple-Prediction-Powered Inference" (2026), which routes each instance to a cost-appropriate subset of predictors. — [arXiv 2601.20819](https://arxiv.org/html/2601.20819v1)
- A 2026 tutorial, "Demystifying PPI" (Song et al.), surveys the variant family. — [arXiv 2605.08429](https://arxiv.org/pdf/2605.08429)
- Prediction-Powered Ranking (Chatzi et al., NeurIPS 2024) combines a few human pairwise comparisons with many LLM comparisons to produce rank-sets with a coverage guarantee, using PPI as a subroutine. — [arXiv 2402.17826](https://arxiv.org/abs/2402.17826); [NeurIPS 2024](https://papers.neurips.cc/paper_files/paper/2024/hash/cd47cd67caa87f5b1944e00f6781598f-Abstract-Conference.html)

### Inferences
- For the solver, Y is the expensive sample v, f is a cheap predictor such as the one-discard-shorter value or a learned net, and the "unlabeled" pool is extra draws evaluated only cheaply. That is exactly MFMC/ACV with an estimated control mean, which was already measured: correlation 0.88–0.91 and a 3.1–5.6x variance cut on paired differences, but no wall-clock gain. PPI++'s λ tuning is the standard optimal-CV coefficient with a (1+n/N) shrink. Expect nothing beyond the ACV result.
- Active inference is the one structurally new idea. For each draw, evaluate the cheap predictor; run the expensive recursive solve only with probability π(x), roughly proportional to the predicted residual standard deviation |v − f| given x; then IPW-correct. This saves expensive calls when residual variance is very uneven across draws (for example, many draws where the outcome is nearly determined). If residual spread is uniform, the gain is about nil. A learned residual-variance model is cheap to train from the solver's free labels. This is an untested hypothesis; no source evaluates it on a selection problem.
- Stratified PPI's gain condition (predictor quality varies by stratum) suggests stratifying on the predictor's confidence rather than on raw state features. The solver's earlier stratification gave at most 1.4x, so expectations should stay modest.
- PPI's guarantees are coverage and validity guarantees for one parameter. Rank-sets give simultaneous coverage. None of these reduce the stopping time of a sequential selection procedure beyond what an equivalent variance cut gives.

### Gaps
- No quantitative sample-saving figures were found for active or stratified PPI in the text I could fetch; they are only in figures.
- I found no PPI work on sequential best-arm selection with common random numbers.

## Q2. Neural and learned control variates: gains, costs, known-integral requirement

### Takeaway
Unbiasedness in the neural control-variate line comes from building the network so its integral is known exactly: a normalizing flow in Müller et al. 2020, or an antiderivative network evaluated at the 2^d corners in Li et al. 2024. Both are demonstrated only in low dimension (2D/3D) on continuous domains, with gains of about 2x over plain MC at equal time in the one number I could extract. The transferable principle for the solver is cheaper than any of this: any learned function of the random draw whose exact expectation can be computed works as a classical control variate. Its gain is 1/(1−ρ²) on top of what is already in use.

### Cited Findings
- Müller et al., "Neural Control Variates" (SIGGRAPH Asia 2020): a normalizing flow models the integrand shape and a second network infers the integral; a variance-minimising loss is used; the method is unbiased. — [arXiv 2006.01524](https://arxiv.org/abs/2006.01524); [NVIDIA](https://research.nvidia.com/publication/2020-11_neural-control-variates)
- Li, Yang, Zhao, Deng, Guibas, Hariharan, Wetzstein, "Neural Control Variates with Automatic Integration" (SIGGRAPH 2024; arXiv 23 Sep 2024):
  - The network learns the antiderivative, so the integrand is its autodiff derivative and the integral is a signed sum over the 2^d corners. This makes it unbiased for any architecture.
  - Test problems are 2D/3D only, and the authors note that the 2^d cost limits scaling.
  - Training takes 25k Adam steps plus about 12 minutes of data generation, and per-step inference is slower than plain walk-on-spheres (WoS).
  - In the 3D Laplace test at a fixed 1-hour budget, MSE was 2.76e-5 against 5.45e-5 for WoS without a control variate (about 2x), 2.29e-4 for a polynomial control variate, and 2.4e-3 for a normalizing-flow control variate.
  - — [arXiv 2409.15394](https://arxiv.org/html/2409.15394v1)
- Wan et al. (2018) learned neural control variates with an anti-overfitting constraint. — [arXiv 1806.00159](https://arxiv.org/pdf/1806.00159)
- Control Neighbors (Leluc, Portier, Segers, Zhuman; arXiv 2023, revised Apr 2024; Bernoulli 2025):
  - Nearest-neighbour predictions are used as control variates with no known integral needed.
  - The convergence rate is n^(−1/2)·n^(−1/d) for Lipschitz integrands, which the authors call optimal.
  - The gain fades in high dimension because the control is piecewise constant on Voronoi cells.
  - — [arXiv 2305.06151](https://arxiv.org/abs/2305.06151v3)

### Inferences
- The solver's randomness is a discrete card draw, not a continuous low-dimensional domain. The 2^d-corner and normalizing-flow constructions do not map onto it. What does map is this: if the draw distribution can be enumerated, or summed exactly by a DP as the current control c already is, then any learned g(draw) has an exactly computable mean E[g]. In that case g is a classical control variate with no mean-estimation cost and no ACV overhead. Examples are a small net or lookup over hand features of the post-draw hand, or a table indexed by (rank or suit counts).
- Expected gain: the residual variance is multiplied by (1−ρ²). The current DP control at ρ 0.74–0.84 implies a theoretical factor of 2.2–3.4x, against a measured 1.85–2.8x. A learned g matching the ACV correlation (0.88–0.91) would give 4.4–5.8x theoretical. Unlike ACV, it adds no sampling cost. The overhead is the exact-mean computation once per (state, action) plus one g evaluation per sample, which must stay well under the 3–5 ms per sample. Combining g with c as a two-control regression gains only via the part of g not already explained by c.
- Caveat: by the solver's own finding, at 4 discards the bottleneck is near-tied actions, not variance (see Q5). This would mostly help the 3-discard regime and the separation of clearly different actions.
- Control Neighbors needs a metric on states and has the same unknown-integral issue in disguise. It is unlikely to beat a control with an exact mean.

### Gaps
- I found no 2025–2026 neural control-variate work on discrete or combinatorial domains, or for game-tree values.
- I did not retrieve Stein control-functional updates from 2023–2026.

## Q3. Multifidelity Monte Carlo / ACV / MLBLUE advances 2023–2026 and evidence of failure

### Takeaway
Recent work (2023–2026) focuses on the cost and error of estimating the model covariances, through pilot samples. Its central negative finding fits the solver's experience: richer estimators (MLBLUE, generalized ACV) can do worse than simple MFMC, or even plain MC, when pilot samples are few, and pilot cost is usually ignored in the reported gains. Multifidelity best-arm identification (Poiani et al., NeurIPS 2024) is the selection-specific analogue.

### Cited Findings
- Model covariances are generally unknown and are estimated from pilot samples. Multi-output ACV covariances need about as many pilot samples as standard ACV. — [arXiv 2310.00125](https://ar5iv.labs.arxiv.org/html/2310.00125)
- Xu (May 2025) adds pilot cost to MLBLUE's total cost, which is usually omitted. It uses an adaptive exploration–exploitation algorithm that accounts for error from estimated statistics. — [arXiv 2505.09828](https://arxiv.org/html/2505.09828v2)
- With small pilot sizes, MLBLUE and generalized ACV can have much higher variance than MFMC or WRDIFF, because of spurious cross-correlations in the pilot data. A correlation-adjustment fix is proposed. — [arXiv 2605.23016](https://arxiv.org/pdf/2605.23016)
- Multi-output ACV estimators can perform worse than plain MC with few pilot samples; this is cited in a high-dimensional MFMC paper. — [arXiv 2610.25016](https://arxiv.org/pdf/2610.25016)
- Bayesian covariance uncertainty has been used to decide when to stop pilot sampling (2025). — [arXiv 2508.18490](https://arxiv.org/pdf/2508.18490)
- Optimal Multi-Fidelity BAI (Poiani, Degenne, Kaufmann, Metelli, Restelli; NeurIPS 2024; arXiv Jun 2024, rev. May 2025) gives a tight instance-dependent lower bound on cost complexity and an asymptotically cost-optimal gradient-based algorithm. It treats low fidelity as a biased mean with a known maximum bias, and identifies an optimal fidelity per arm. Earlier work is IISE (NeurIPS 2022). — [arXiv 2406.03033](https://arxiv.org/abs/2406.03033v1); [NeurIPS 2024](https://proceedings.neurips.cc/paper_files/paper/2024/hash/dc9e095f668044e7a0909a4ea3926beb-Abstract.html); [NeurIPS 2022](https://nips.cc/virtual/2022/poster/54031)

### Inferences
- The solver's ACV failure has two causes: the cost overhead (about 25% per expensive sample at 3 discards) and near-ties at 4 discards. Both are consistent with this literature's message that headline variance reductions are measured per expensive sample, not per unit of wall time including pilots and cheap evaluations.
- Multifidelity BAI uses cheap evaluations to eliminate clearly bad arms early, not to estimate the winner more tightly. In the solver, that means screening candidate actions with the cheap one-discard-shorter value, plus a bias margin, then spending expensive samples only on survivors. This differs from ACV, which uses cheap samples to sharpen every arm. Whether it helps depends on how many candidates are clearly dominated. The solver may already do adaptive elimination.

### Gaps
- No wall-clock MFMC results on game or decision problems were found.
- I did not fetch exact variance numbers from the 2026 pilot-correction papers.

## Q4. Variance reduction for ranking and selection / best-arm identification

### Takeaway
Control-variate selection procedures exist and are mature: Nelson & Staum 2006, Tsai & Nelson 2010, and Tsai, Luo, Jiang, Yeh 2023 (adaptive linear and nonlinear control variates in fully sequential indifference-zone (IZ) procedures). On the bandit side, MAB with control variates (2021) and limited control variates (2026) exist for regret. The benefit is the expected one: sample count scales with residual variance σ²(1−ρ²) per pair. The solver already uses this design (control-variate-adjusted paired differences under common random numbers).

### Cited Findings
- Nelson & Staum (ACM TOMACS 2006) give R&S procedures using control-variate estimators instead of sample means. They note that control-variate estimators cost more computation and need good controls. — [Crossref](https://api.crossref.org/works/10.1145%2F1122012.1122015); [WSC06](https://www.informs-sim.org/wsc06papers/040.pdf)
- Tsai & Nelson (IIE Trans. 2010), "Fully sequential selection procedures with control variates", introduce a controlled sum of differences (Controlled Sequential Selection). — [EconPapers](https://econpapers.repec.org/RePEc:taf:uiiexx:v:42:y:2010:i:1:p:71-82)
- Tsai, Luo, Jiang, Yeh (IISE Trans. 55(6):561–573, 2023): an adaptive fully sequential procedure with linear and nonlinear control variates, updating the coefficient and variance as sampling proceeds. The probability of correct selection (PCS) is guaranteed asymptotically as the IZ parameter goes to 0. — [IDEAS](https://ideas.repec.org/a/taf/uiiexx/v55y2023i6p561-573.html); [SJTU](https://acem.sjtu.edu.cn/keylab/activity/85781.html)
- UCB-CV (Verma, Hanawal, Rajkumar 2021) uses linear control-variate estimates for tighter confidence bounds in regret minimisation. UCB-LCV (2026) handles control variates that are observed only sometimes. — [arXiv 2105.03962](https://arxiv.org/abs/2105.03962v3); [arXiv 2603.02100](https://arxiv.org/html/2603.02100v1)
- I found no paper on fixed-confidence BAI with control variates specifically.

### Inferences
- The nonlinear control variates of Tsai et al. 2023 are the closest R&S analogue of a "learned control variate". The solver could use a nonlinear (for example, learned) function of the exact-mean control, but the exact-mean requirement still applies to the transformed control.
- Because the controls are paired-difference controls under common random numbers, the relevant correlation is between the paired differences (v_a − v_b) and (g_a − g_b). A learned g should be trained to predict differences between actions on a shared draw, not each action's value alone. This is a concrete, cheap-to-test change in the training objective.

### Gaps
- No full text was available for Tsai et al. 2023, so I have no empirical sample-saving numbers.

## Q5. When variance reduction does not reduce decision time (near ties)

### Takeaway
Sample complexity for selection scales as Σ σ_i²/Δ_i² · log(1/δ). A k-fold variance cut gives at most a k-fold sample cut, and only for pairs the procedure actually has to resolve. When gaps are below what matters (about 0.1 percentage points here), the cost is set by the stopping rule. The real lever is then an ε-good / indifference-zone or tie-aware stopping rule, not more variance reduction. This matches the solver's ACV result.

### Cited Findings
- Gap-dependent BAI sample-complexity bounds take the form Σ_i Δ_i^{-2}(ln δ^{-1} + ln ln Δ_i^{-1}). The worst case over instances with gap above Δ is Ω((n/Δ²) ln δ^{-1}). A variance-aware variant gets O(Σ(σ_i²/Δ_i² + 1/Δ_i)). — [arXiv 2106.10417](https://arxiv.org/pdf/2106.10417) (via search summary; not independently fetched)
- Standard Track-and-Stop "continue[s] to sample these tied arms excessively". Truong (arXiv May 2025, rev. Mar 2026, to appear in IEEE Trans. Inf. Theory) proposes a tie-aware stopping rule that is asymptotically instance-optimal for multiple optima. — [arXiv 2505.15643](https://export.arxiv.org/abs/2505.15643)
- IZ-free procedures (Fan, Hong, Nelson, Operations Research 2016) avoid a conservatively chosen IZ parameter, which would cause excessive sampling. IZ procedures are typically much more efficient when the IZ parameter is set well. — [Fan, Hong, Nelson 2016](https://jeffhonglab.github.io/uploads/papers/journals/2016_FanHongNelsonOR.pdf); [WSC 2014](https://informs-sim.org/wsc14papers/includes/files/333.pdf)

### Inferences
- For a pair with true gap Δ and paired standard deviation σ, the samples needed scale roughly as σ²/Δ². With Δ = 0.001 and σ for paired differences on the order of 0.05–0.2, an unbounded procedure needs about 2.5e3–4e4 samples per pair. At 60 ms per sample that is minutes, so variance reduction of 3–5x does not change the picture. This illustrates the mechanism; it is not measured on the solver.
- The cure is an explicit indifference zone ε, declaring an ε-tie and stopping, which caps samples at about σ²/ε². Variance reduction then multiplies directly into wall time, because every pair stops at a bounded sample count. With an ε cap in place, the previously rejected ACV, or a learned exact-mean control (Q2), could show its 3–5x on wall clock. It is worth re-testing ACV under an ε-good stopping rule before concluding that it cannot help.
- Ranking of candidate levers for this solver (inference, not evidence):
  1. ε-good / tie-aware stopping at 4 discards.
  2. A learned control variate with an exactly computed mean, trained on paired differences under common random numbers, to raise ρ above 0.84 with no extra sampling cost.
  3. Multifidelity screening to eliminate dominated actions early with cheap values.
  4. Active (uncertainty-weighted) allocation of expensive solves across draws, if residual variance is very uneven.
  5. PPI/PPI++ as such: nothing new over ACV.

### Gaps
- No source quantifies a combined "control-variate + IZ stopping" wall-clock speedup for near-tied systems.
- No source gives the solver-specific σ of paired differences; the numbers above are illustrative.
