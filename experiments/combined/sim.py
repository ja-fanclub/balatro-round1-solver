"""Combined-time harness: play whole rounds following the solver's advice.

A game = a shuffled Standard deck (seeded). Each time the hand holds no winner and discards remain, the solver is
called on (H, R) exactly as the overlay calls it; its keep is played, the next m cards of the shuffled pile are drawn.
Combined time = the sum of the solver's wall times over one game. The command line is bench.py (gen/run/eval/report).
"""
import json, os, random, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PROB = os.path.join(ROOT, 'cache', 'Standard.prob')

def load_edges(path=PROB):
    with open(path) as f:
        nt, ne, _ = map(int, f.readline().split())
        for _ in range(nt): f.readline()
        return [int(f.readline()) for _ in range(ne)]
EDGES = load_edges()
def wins(H): return any(e & ~H == 0 for e in EDGES)

# Race levels per d. LEVELS (inner 3 8 16) is the round-6 setting and the reference inner policy of evalK in bench.py;
# LIGHT (inner 3 4 8) is what the overlay runs since round 7.
LEVELS = {2: "16 16 4096 0 2", 3: "3 8 16 0 1.5  16 8 4096 0 2", 4: "3 8 16 0 1.5  2 4 8 0 1.5  16 4 4096 0 2"}
LIGHT = {2: LEVELS[2], 3: "3 4 8 0 1.5  16 8 4096 0 2", 4: "3 4 8 0 1.5  2 4 8 0 1.5  16 4 4096 0 2"}
# a config = (env overrides, per-d level strings); 'prod' = the overlay's settings (overlay/Sources/Solver.swift)
CONFIGS = {
    'prod': ({'COND': '1', 'RACE_BUDGET': '5', 'RESCORE': '-1', 'RESCORE_IN': '4', 'RACE_SH': '1', 'RACE_TOPN': '3',
              'RACE_CV': '1', 'RACE_ADAPT': '1'}, LIGHT),
}

def solve(H, R, d, cfg, binary='./v2'):
    """One `v2 race` call on hand H and draw pile R with d discards left; cfg is a CONFIGS name or a config."""
    env = dict(os.environ); env.update({'RACE_R': '1', 'THREADS': '14'})
    e, lv = CONFIGS[cfg] if isinstance(cfg, str) else cfg
    env.update(e)
    args = [binary, PROB, 'race', str(d)] + (lv[d].split() if d >= 2 else []) + ['0']
    t0 = time.time()
    out = subprocess.run(args, input=f"{H} {R}\n", capture_output=True, text=True, env=env, cwd=ROOT).stdout
    wall = time.time() - t0
    lines = out.strip().split('\n'); f = lines[0].split()
    res = {'K': int(f[2]), 'v': float(f[1]), 't': float(f[3]), 'wall': wall}
    if 'se' in f: res['se'] = float(f[f.index('se') + 1])
    for ln in lines[1:]:
        if ln.startswith('top'):
            g = ln.split()[1:]; res['top'] = [[int(g[i]), float(g[i+1]), float(g[i+2])] for i in range(0, len(g), 3)]
    return res

def deal(g):
    """Game g's shuffled deck (card indices 0..51, as in Standard masks)."""
    rng = random.Random(1000003 * g + 17); deck = list(range(52)); rng.shuffle(deck)
    return deck

def play(g, d, cfg, log, binary='./v2'):
    """Play game g with d discards following cfg's advice; log(...) gets every solver call. Returns 1 if the hand wins."""
    deck = deal(g); H = sum(1 << c for c in deck[:8]); pile = deck[8:]
    step = 0
    while True:
        if wins(H): return 1
        if d == 0: return 0
        R = sum(1 << c for c in pile)
        r = solve(H, R, d, cfg, binary)
        log({'game': g, 'step': step, 'd': d, 'H': H, 'R': R, **r})
        K = r['K']; m = bin(H).count('1') - bin(K).count('1')
        H = K | sum(1 << c for c in pile[:m]); pile = pile[m:]; d -= 1; step += 1

