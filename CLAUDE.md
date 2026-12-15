# Balatro round-1 solver

**Read `HANDOFF.md` in full before doing anything.** It is the single source of truth: setup, code architecture, validated results, measured facts, and the tried-and-rejected list (don't retry those without new information). `RESEARCH_4d.md` holds the ranked plan for the next speedups.

Rules for this project:
- Build: `clang -O3 -mcpu=native -Wall -Wextra -o v2 v2.c -lm` (must have 0 warnings). Python: use `.venv/bin/python`.
- Erratic is a separate build (`erratic/build.sh` → `v2e`, `erratic/mkprob`); the regression suite needs it. Erratic code stays behind `#ifdef ERRATIC` / in `erratic/`, so the normal `v2` machine code doesn't change (check with `otool -tV v2`).
- After any change to `v2.c`: `tests/regress.sh ./v2 <outdir> && diff -r tests/golden <outdir>` must be empty. An intentional output change must be explained, and the golden set regenerated.
- Edit `v2.c` by replacing exact, unique snippets (never by line-number slicing).
- Keep `HANDOFF.md` current: new measurements, results and failed attempts go there, not in new side files.
- `archive/` and `results/history/` are history only; don't build on them.
