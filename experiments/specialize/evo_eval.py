"""Round 8: evaluator for the code search on the counting loop (P_dp1: dp1_step_t, sufW_t, fwd_t, their clones).

  evo_eval.py extract <v2.c> <region.c>                 write the current region to a file (the seed for proposals)
  evo_eval.py check <base v2.c> <region.c> <name>       splice, build, exactness gates -> binary <scratch>/<name>
  evo_eval.py time <reps> <bin_ref> <bin1> [bin2 ...]   interleaved timing of the counting-heavy tasks (kbench)

Exactness gates (all must hold; a candidate that fails any is rejected, whatever its speed):
  0 warnings with -Wall -Wextra; dp1check on Standard, Abandoned, Plasma, Checkered with max diff exactly 0 (P_dp1 vs
  the generic P_dp, every cached category); catcheck on Standard and Plasma exactly 0; and the hidden checks: exact V1
  values and best keeps on 4,000 recorded states (results/v1_states4000.txt) identical to the golden output, and the
  exact test action value identical to the golden digits.
"""
import os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCR = os.environ.get('EVO_DIR', os.path.join(os.environ.get('TMPDIR', '/tmp'), 'evo'))
START = '// ---- P_dp1: same DP as P_dp'
END = '    return win / binom(Ncur, m);\n}\n'

def region(src):
    i = src.index(START); j = src.index(END, src.index('static double P_dp1(u64 K, int m){', i)) + len(END)
    return i, j

def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT, **kw)

def check(base, reg, name):
    os.makedirs(SCR, exist_ok=True)
    src = open(base).read(); i, j = region(src)
    out_c = os.path.join(SCR, name + '.c'); out_b = os.path.join(SCR, name)
    open(out_c, 'w').write(src[:i] + open(reg).read() + src[j:])
    b = sh(['clang', '-O3', '-mcpu=native', '-Wall', '-Wextra', '-o', out_b, out_c, '-lm'])
    if b.returncode or 'warning' in b.stderr:
        return f'REJECT build: {b.stderr.strip()[:800]}'
    for deck, n in (('Standard', 2000), ('Abandoned', 2000), ('Plasma', 2000), ('Checkered', 1000)):
        o = sh([out_b, f'cache/{deck}.prob', 'dp1check', str(n)], timeout=600).stdout.strip().splitlines()
        if not o or not o[-1].endswith('max diff 0.00e+00'): return f'REJECT dp1check {deck}: {o[-1:] }'
    for deck in ('Standard', 'Plasma'):
        o = sh([out_b, f'cache/{deck}.prob', 'catcheck', '1000'], timeout=600).stdout.strip().splitlines()
        if not o or not o[-1].endswith('max diff 0.00e+00'): return f'REJECT catcheck {deck}: {o[-1:]}'
    q = sh([out_b, 'cache/Standard.prob', 'query'], input=open(os.path.join(ROOT, 'results/v1_states4000.txt')).read(), timeout=900).stdout
    if q != open(os.path.join(ROOT, 'tests/golden/query4000.txt')).read(): return 'REJECT query4000 differs from golden'
    e = sh([out_b, 'cache/Standard.prob', 'exactK', '141287546224992', '141287546159104'], env=dict(os.environ, THREADS='1'), timeout=600).stdout
    e = re.sub(r'[0-9]+\.[0-9]+s', 'Ts', e)
    if e != open(os.path.join(ROOT, 'tests/golden/exactK_t1.txt')).read(): return 'REJECT exactK differs from golden'
    return f'PASS {out_b}'

if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'extract':
        src = open(sys.argv[2]).read(); i, j = region(src); open(sys.argv[3], 'w').write(src[i:j])
    elif cmd == 'check':
        print(check(sys.argv[2], sys.argv[3], sys.argv[4]))
    elif cmd == 'time':
        os.execv(sys.executable, [sys.executable, os.path.join(ROOT, 'experiments/specialize/kbench.py'), sys.argv[2],
                                  'exk,r3t1,pr3,lr3,r4'] + sys.argv[3:])
