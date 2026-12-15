"""Fixed-work speed benchmark for v2 binaries (round 8).

  kbench.py <reps> <task,task,...|all> <bin1> [bin2 ...]

Runs every task on every binary, interleaved (rotating order per repetition, so load drift hits all alike), and
checks that all binaries print the same output once timings are stripped (every task is deterministic). Prints
the median wall time per task and binary, and each binary's ratio to the first one.
"""
import os, re, subprocess, sys, time, statistics

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
O9 = [l.strip() for l in open(os.path.join(ROOT, 'results/openings9.txt')) if l.strip()]
OP = [l.strip() for l in open(os.path.join(ROOT, 'results/round5/openings_painted.txt')) if l.strip()]
OA = [l.strip() for l in open(os.path.join(ROOT, 'results/round5/openings_abandoned.txt')) if l.strip()]
OC = [l.strip() for l in open(os.path.join(ROOT, 'results/round5/openings_checkered.txt')) if l.strip()]
OL = ['2216237728344', '141876535340', '103280574520']                      # Plasma (HANDOFF 7.1)
RACE = {'COND': '1', 'RACE_CV': '1', 'RESCORE_IN': '4', 'RESCORE': '256', 'THREADS': '14'}
L3 = '3 4 8 0 1.5  16 8 64 0 2  0'.split()
L4 = '3 4 8 0 1.5  2 4 8 0 1.5  16 4 24 0 2  0'.split()
L2 = '16 16 512 0 2  0'.split()
TASKS = {   # name: (deck, args, env, stdin)
    'exk':  ('Standard', ['exactK', O9[0], '141287546159104'], {'THREADS': '1'}, ''),
    'cert': ('Standard', ['exact2'], {'CERT': '1e-9', 'THREADS': '14'}, '\n'.join(O9[:4]) + '\n'),
    'r2':   ('Standard', ['race', '2'] + L2, RACE, '\n'.join(O9[:6]) + '\n'),
    'r3':   ('Standard', ['race', '3'] + L3, RACE, '\n'.join(O9[:3]) + '\n'),
    'r4':   ('Standard', ['race', '4'] + L4, RACE, O9[0] + '\n'),
    'r3t1': ('Standard', ['race', '3'] + L3, dict(RACE, THREADS='1', RESCORE='32'), O9[0] + '\n'),
    'pr2':  ('Standard', ['race', '2'] + L2, RACE, '\n'.join(OP[:3]) + '\n'),
    'pr3':  ('Standard', ['race', '3'] + L3, RACE, OP[0] + '\n'),
    'pcert': ('Standard', ['exact2'], {'CERT': '1e-9', 'THREADS': '14'}, OP[2] + '\n'),
    'ar3':  ('Abandoned', ['race', '3'] + L3, RACE, '\n'.join(OA[:3]) + '\n'),
    'cr3':  ('Checkered', ['race', '3'] + L3, RACE, '\n'.join(OC[:2]) + '\n'),
    'lr3':  ('Plasma', ['race', '3'] + L3, RACE, '\n'.join(OL[:2]) + '\n'),
}

def norm(out):
    lines = []
    for l in out.splitlines():
        l = re.sub(r'[0-9]+\.[0-9]+s\b', 'Ts', l)
        t = l.split()
        if len(t) >= 6 and t[0].isdigit() and re.fullmatch(r'[0-9.]+', t[3] or '') and '.' in t[3]: t[3] = 'T'
        lines.append(' '.join(t))
    return '\n'.join(lines)

def run(binary, task):
    deck, args, env, stdin = TASKS[task]
    e = dict(os.environ); e.update(env)
    t = time.perf_counter()
    p = subprocess.run([binary, f'cache/{deck}.prob'] + args, input=stdin, capture_output=True, text=True, env=e, cwd=ROOT)
    dt = time.perf_counter() - t
    if p.returncode: sys.exit(f'{binary} {task} failed: {p.stderr[-500:]}')
    return dt, norm(p.stdout)

def main():
    reps = int(sys.argv[1]); tasks = list(TASKS) if sys.argv[2] == 'all' else sys.argv[2].split(','); bins = sys.argv[3:]
    times = {(b, t): [] for b in bins for t in tasks}; ref = {}
    for r in range(reps):
        for t in tasks:
            order = bins[r % len(bins):] + bins[:r % len(bins)]
            for b in order:
                dt, o = run(b, t); times[(b, t)].append(dt)
                if t not in ref: ref[t] = (b, o)
                elif o != ref[t][1]: print(f'OUTPUT DIFFERS: {t}: {b} vs {ref[t][0]}', flush=True)
        print(f'rep {r + 1}/{reps} done', file=sys.stderr, flush=True)
    print(f'{"task":>6} ' + ' '.join(f'{os.path.basename(b):>14}' for b in bins))
    for t in tasks:
        base = statistics.median(times[(bins[0], t)])
        cells = []
        for b in bins:
            m = statistics.median(times[(b, t)]); cells.append(f'{m:7.3f} ({m / base:5.3f})')
        print(f'{t:>6} ' + ' '.join(f'{c:>14}' for c in cells))

if __name__ == '__main__':
    main()
