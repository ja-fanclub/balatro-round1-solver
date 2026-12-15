#!/bin/bash
# Regression suite for the C solver. Every output is deterministic once timings are stripped.
#   tests/regress.sh [binary] [outdir]          run all checks, write normalised outputs to outdir
#   tests/regress.sh ./v2 tests/golden          (re)create the golden set
#   diff -r tests/golden <outdir>               must be empty
# Full run ~5 min on 14 cores (THREADS=14).
set -euo pipefail
BIN=${1:-./v2}; OUT=${2:-/tmp/v2_regress}; T=${THREADS:-14}
cd "$(dirname "$0")/.."
mkdir -p "$OUT"
strip_t(){ sed -E "s/[0-9]+\.[0-9]+s/Ts/g"; }        # "12.3s" -> "Ts"
OA=141287546224992; OB=61692943859712; AB=143949578432; PL=103280574520; PT=283794796708384; CK=565428150616256

# 1. probability kernels (DP vs DFS, category DPs, specialised DP)
for d in Standard Abandoned Plasma; do
  $BIN cache/$d.prob validate 3000 8  > "$OUT/validate_$d.txt"
  $BIN cache/$d.prob catcheck 1000    > "$OUT/catcheck_$d.txt"
  $BIN cache/$d.prob dp1check 2000    > "$OUT/dp1check_$d.txt"
done
$BIN cache/Standard.prob validate 800 10 > "$OUT/validate_Painted.txt"
# Checkered: 52 physical cards with flush groups (validate is slow: 47,873 edges in the DFS)
$BIN cache/Checkered.prob validate 300 8 > "$OUT/validate_Checkered.txt" 2>/dev/null
$BIN cache/Checkered.prob catcheck 500    > "$OUT/catcheck_Checkered.txt"
$BIN cache/Checkered.prob dp1check 1000   > "$OUT/dp1check_Checkered.txt"

# 2. exact V1 on 4000 states (values and best keeps) + V1 benchmark values
$BIN cache/Standard.prob query < results/v1_states4000.txt > "$OUT/query4000.txt" 2>/dev/null
$BIN cache/Standard.prob bench_v1 200 8 5 > "$OUT/bench_v1.txt" 2>/dev/null

# 3. exact action values (single and multi-process)
THREADS=1  $BIN cache/Standard.prob exactK $OA 141287546159104 | strip_t > "$OUT/exactK_t1.txt"
THREADS=$T $BIN cache/Standard.prob exactK $OA 141287512604672 | strip_t | sed -E 's/cat cache hit [0-9]+%//' > "$OUT/exactK_A_winner.txt"

# 4. fully exact 2-discard solve (opening B) with per-action log
echo $OB | THREADS=$T $BIN cache/Standard.prob exact2 v 2> >(strip_t > "$OUT/exact2_B_log.txt") | strip_t > "$OUT/exact2_B.txt"
sleep 1

# 5. CERT pipeline on the nine openings + one Abandoned, one Plasma, one Painted and one Checkered opening
CERT=1e-9 THREADS=$T $BIN cache/Standard.prob exact2 < results/openings9.txt | strip_t > "$OUT/cert_9openings.txt"
echo $AB | CERT=1e-9 THREADS=$T $BIN cache/Abandoned.prob exact2 | strip_t > "$OUT/cert_abandoned.txt"
echo $PL | CERT=1e-9 THREADS=$T $BIN cache/Plasma.prob exact2 | strip_t > "$OUT/cert_plasma.txt"
echo $PT | CERT=1e-9 THREADS=$T $BIN cache/Standard.prob exact2 | strip_t > "$OUT/cert_painted.txt"   # Painted: 10-card hand
echo $CK | CERT=1e-9 THREADS=$T $BIN cache/Checkered.prob exact2 | strip_t > "$OUT/cert_checkered.txt"

# 6. racing solver (approximate): 2 discards config B+COND on 9 openings, 3 discards fast config on 2
COND=1 $BIN cache/Standard.prob race 2 5 32 256 0 2 5 < results/openings9.txt | awk '{$4="T"; print}' > "$OUT/race_d2.txt"
head -2 results/openings9.txt | $BIN cache/Standard.prob race 3 5 16 64 0 2  3 8 32 0 1.5  3 | awk '{$4="T"; print}' > "$OUT/race_d3.txt"

# 7. round 7: exact count control vs P_see; control variates through the worker pool (and the same values with
#    per-batch forks); paired keep values with control variates
for d in Standard Checkered; do $BIN cache/$d.prob cvcheck 1000 > "$OUT/cvcheck_$d.txt"; done
COND=1 RACE_CV=1 THREADS=$T $BIN cache/Standard.prob race 2 5 32 256 0 2 5 < results/openings9.txt | awk '{$4="T"; print}' > "$OUT/race_cv_d2.txt"
COND=1 RACE_CV=1 RACE_POOL=0 THREADS=$T $BIN cache/Standard.prob race 2 5 32 256 0 2 5 < results/openings9.txt | awk '{$4="T"; print}' > "$OUT/race_cv_d2_fork.txt"
cmp -s "$OUT/race_cv_d2.txt" "$OUT/race_cv_d2_fork.txt" || echo "regress: pool and fork outputs differ" >&2
echo "$OA 141287512604672 141287277723648 141287546159104" | COND=1 RACE_CV=1 NEVAL=512 THREADS=$T $BIN cache/Standard.prob evalK 2 16 16 4096 0 2 0 | strip_t > "$OUT/evalK_cv.txt"

# 8. draw sampler
$BIN cache/Standard.prob vsample $OA 141287546159104 300 > "$OUT/vsample.txt"
# 9. Erratic (separate binary v2e from erratic/build.sh; env ERRBIN): problem generator vs the Python rules, the
#    kernels vs the DFS ground truth (Flush House included) on a full deck and a 38-card mid-round pile, and a race
EB=${ERRBIN:-./v2e}
.venv/bin/python erratic/test_mkprob.py > "$OUT/erratic_mkprob.txt"
erratic/mkprob "$OUT/e0.prob" < erratic/deck_seed0.txt 2> "$OUT/erratic_mkprob_deck.txt"
erratic/mkprob "$OUT/p0.prob" < erratic/pile_seed0.txt 2> "$OUT/erratic_mkprob_pile.txt"
for e in e0 p0; do
  $EB "$OUT/$e.prob" validate 1000 8 > "$OUT/erratic_validate_$e.txt"
  $EB "$OUT/$e.prob" catcheck 500    > "$OUT/erratic_catcheck_$e.txt"
  $EB "$OUT/$e.prob" dp1check 1000   > "$OUT/erratic_dp1check_$e.txt"
done
echo "9399533578 265478373365" | RACE_R=1 COND=1 RACE_CV=1 THREADS=$T $EB "$OUT/p0.prob" race 2 5 32 256 0 2 5 | awk '{$4="T"; print}' > "$OUT/erratic_race_d2.txt"
rm -f "$OUT/e0.prob" "$OUT/p0.prob"
echo "regress: outputs in $OUT"
