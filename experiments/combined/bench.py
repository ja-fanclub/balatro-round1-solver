"""Combined-time benchmark on the states of recorded games.

  bench.py gen <config> <d> <g0> <g1> <traj.jsonl>     play games g0..g1-1 with <config>, one JSON line per solver call
  bench.py run <config> <traj.jsonl> <out.jsonl>       solve every d >= 2 state of the games with <config>
  bench.py runmany <c1,c2,...> <traj.jsonl> <out.jsonl>  the same for several configs, interleaved state by state
                                                       (rotating order), so machine-load drift hits every config alike
  bench.py eval <traj.jsonl> <out.jsonl ...>          evalK every distinct pick per state (paired, shared draws) -> <traj>.vals
  bench.py report <traj.jsonl> <ref config|traj> <out.jsonl ...>     (env GAMES=n: only games < n)

Combined time of a game = sum of the solver's wall times over its states (the d = 1 calls are a few ms and are taken
from the trajectory). Regret of a pick = value(reference config's pick) - value(pick), both from one evalK run on the
same draws under one fixed inner policy (sim.LEVELS, RESCORE_IN=8, NEVAL draws per d), so the difference is paired;
mean regret per game sums over its states. Configs are named as in HANDOFF section 13.
"""
import json, os, subprocess, sys, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sim
from sim import CONFIGS, LEVELS, LIGHT, solve, ROOT, PROB

P = {'COND': '1', 'RESCORE': '-1', 'RESCORE_IN': '8', 'RACE_SH': '1', 'RACE_TOPN': '3'}
def cfg(budget, **kw):
    e = dict(P); e['RACE_BUDGET'] = str(budget); e.update({k: str(v) for k, v in kw.items()}); return (e, LEVELS)
for b in (0.5, 1, 1.25, 2, 2.5, 5, 10, 20):
    CONFIGS[f'b{b}'] = cfg(b)
    CONFIGS[f'cv{b}'] = cfg(b, RACE_CV=1)
    CONFIGS[f'ad{b}'] = cfg(b, RACE_CV=1, RACE_ADAPT=1)
    CONFIGS[f'ae{b}'] = cfg(b, RACE_CV=1, RACE_ADAPT=1, ADAPT_EPS=0.003)
# with the persistent worker pool: p = plain, pad = CV + adaptive (z/eps), pec = CV + adaptive (EOC), pil = light inner
for b in (1.25, 2.5, 5):
    CONFIGS[f'p{b}'] = cfg(b)
    CONFIGS[f'pad{b}'] = cfg(b, RACE_CV=1, RACE_ADAPT=1)
    CONFIGS[f'pec{b}'] = cfg(b, RACE_CV=1, RACE_ADAPT=2, ADAPT_EOC=0.0003)
    CONFIGS[f'pecb{b}'] = cfg(b, RACE_CV=1, RACE_ADAPT=2, ADAPT_EOC=0.001)
    e, _ = cfg(b, RACE_CV=1, RACE_ADAPT=1, RESCORE_IN=4); CONFIGS[f'pil{b}'] = (e, LIGHT)
    e, _ = cfg(b, RACE_CV=1, RACE_ADAPT=2, ADAPT_EOC=0.0003, RESCORE_IN=4); CONFIGS[f'pilec{b}'] = (e, LIGHT)
    e, _ = cfg(b, RACE_CV=1, RACE_ADAPT=1, RESCORE_IN=0); CONFIGS[f'pil0{b}'] = (e, LIGHT)

# round-7 recheck on an idle machine: each piece of the overlay setting switched off, and a wider indifference zone
e, _ = cfg(5, RACE_CV=1, RESCORE_IN=4); CONFIGS['pilnoad5'] = (e, LIGHT)                  # no adaptive stop
e, _ = cfg(5, RACE_ADAPT=1, RESCORE_IN=4); CONFIGS['pilnocv5'] = (e, LIGHT)               # no control variates
e, _ = cfg(5, RACE_CV=1, RACE_ADAPT=1, RESCORE_IN=4, ADAPT_EPS=0.003); CONFIGS['pie5'] = (e, LIGHT)
e, _ = cfg(5, RACE_CV=1, RACE_ADAPT=1, RESCORE_IN=4, SUFCUT=0, THREADS=18); CONFIGS['pilst5'] = (e, LIGHT)   # no suffix memo, 18 workers

SHORT8 = {2: "8 16 4096 0 2", 3: "3 4 8 0 1.5  8 8 4096 0 2", 4: "3 4 8 0 1.5  2 4 8 0 1.5  8 4 4096 0 2"}
e, _ = cfg(5, RACE_CV=1, RACE_ADAPT=1, RESCORE_IN=4); CONFIGS['pis8_5'] = (e, SHORT8)

def states(traj):
    return [json.loads(l) for l in open(traj) if '"K"' in l]

def run(c, traj, out, binary='./v2'):
    done = set()
    if os.path.exists(out):
        done = {(x['game'], x['step']) for x in map(json.loads, open(out)) if x['cfg'] == c}
    with open(out, 'a') as fo:
        for s in states(traj):
            if s['d'] < 2 or (s['game'], s['step']) in done: continue
            r = solve(s['H'], s['R'], s['d'], c, binary)
            fo.write(json.dumps({'cfg': c, 'game': s['game'], 'step': s['step'], 'd': s['d'], **r}) + '\n'); fo.flush()

def runmany(cs, traj, out, binaries=None, games=None):
    """Interleaved run: for each state, every config in a rotating order. binaries: optional {config: path};
    games: only games < games."""
    binaries = binaries or {}
    done = set()
    if os.path.exists(out):
        done = {(x['cfg'], x['game'], x['step']) for x in map(json.loads, open(out))}
    todo = [s for s in states(traj) if s['d'] >= 2 and (games is None or s['game'] < games)]
    with open(out, 'a') as fo:
        for i, s in enumerate(todo):
            for c in cs[i % len(cs):] + cs[:i % len(cs)]:
                if (c, s['game'], s['step']) in done: continue
                r = solve(s['H'], s['R'], s['d'], c, binaries.get(c, './v2'))
                fo.write(json.dumps({'cfg': c, 'game': s['game'], 'step': s['step'], 'd': s['d'], **r}) + '\n'); fo.flush()

def evalk(traj, outs, neval={2: 4096, 3: 2048, 4: 512}, binary='./v2'):
    vf = traj + '.vals'; have = collections.defaultdict(dict)
    if os.path.exists(vf):
        for x in map(json.loads, open(vf)): have[(x['game'], x['step'])].update({int(k): v for k, v in x['vals'].items()})
    picks = collections.defaultdict(set)
    for o in outs:
        for x in map(json.loads, open(o)): picks[(x['game'], x['step'])].add(x['K'])
    st = {(s['game'], s['step']): s for s in states(traj)}
    with open(vf, 'a') as fo:
        for key, ks in sorted(picks.items()):
            s = st[key]; base = s['K']                      # the trajectory's own pick is the pairing anchor
            need = [k for k in ks if k not in have[key]]
            if not need: continue
            if len(ks) == 1:                                # every config agrees: regret 0, nothing to evaluate
                vals = {s['K']: {'v': 0, 'se': 0, 'diff': 0, 'dse': 0}}; have[key] = vals
                fo.write(json.dumps({'game': key[0], 'step': key[1], 'd': s['d'], 'vals': {str(k): v for k, v in vals.items()}}) + '\n'); fo.flush(); continue
            ks2 = [base] + [k for k in sorted(ks) if k != base]   # re-evaluate all, on the same draws, for pairing
            env = dict(os.environ); env.update({'RACE_R': '1', 'THREADS': '14', 'COND': '1', 'RESCORE_IN': '8', 'RACE_CV': '1',
                                                'NEVAL': str(neval[s['d']])})
            args = [binary, PROB, 'evalK', str(s['d'])] + LEVELS[s['d']].split() + ['0']
            o = subprocess.run(args, input=' '.join(map(str, [s['H'], s['R']] + ks2)) + '\n', capture_output=True, text=True, env=env, cwd=ROOT).stdout
            f = o.split(); vals = {}
            for i, t in enumerate(f):
                if t.startswith('K') and t[1:].isdigit():
                    k = int(f[i+1]); vals[k] = {'v': float(f[i+2]), 'se': float(f[i+4]), 'diff': float(f[i+6]), 'dse': float(f[i+8])}
            have[key] = vals
            fo.write(json.dumps({'game': key[0], 'step': key[1], 'd': s['d'], 'vals': {str(k): v for k, v in vals.items()}}) + '\n'); fo.flush()

def report(traj, ref, outs, games=None):
    """Per config: combined time per game, mean time per state by d, regret per game against ref (a config or 'traj').
    The ± is a rough SE: per differing pick, the larger of the two paired SEs. games: only games < games."""
    keep = lambda g: games is None or g < games
    vals = {}
    vf = traj + '.vals'
    for x in map(json.loads, open(vf)): vals[(x['game'], x['step'])] = {int(k): v for k, v in x['vals'].items()}
    st = [s for s in states(traj) if keep(s['game'])]
    G = len({x['game'] for x in map(json.loads, open(traj)) if 'result' in x and keep(x['game'])})
    t1 = collections.defaultdict(float)
    for s in st:
        if s['d'] == 1: t1[s['game']] += s['wall']
    res = collections.defaultdict(list)
    for o in outs:
        for x in map(json.loads, open(o)):
            if keep(x['game']): res[x['cfg']].append(x)
    refpick = {(x['game'], x['step']): x['K'] for x in (st if ref == 'traj' else res[ref])}
    print(f'{"config":>10} {"comb t/game":>11} {"t by d":>22} {"regret/game (pts)":>18} {"±":>5} {"same pick":>9}')
    for c, xs in res.items():
        tg = collections.defaultdict(float); byd = collections.defaultdict(list); reg = 0; var = 0; same = 0; n = 0
        for x in xs:
            key = (x['game'], x['step']); tg[x['game']] += x['wall']; byd[x['d']].append(x['wall'])
            if key in refpick and key in vals and x['K'] in vals[key] and refpick[key] in vals[key]:
                a, b = vals[key][refpick[key]], vals[key][x['K']]
                reg += a['diff'] - b['diff']; n += 1; same += x['K'] == refpick[key]
                var += 0 if x['K'] == refpick[key] else max(a['dse'], b['dse']) ** 2
        comb = (sum(tg.values()) + sum(t1.values())) / G
        tbd = ' '.join(f'd{d}:{sum(v)/len(v):.2f}' for d, v in sorted(byd.items()))
        print(f'{c:>10} {comb:11.2f} {tbd:>22} {100*reg/G:18.3f} {100*var**.5/G:5.2f} {same:4d}/{n}')

if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'gen':
        c, d, g0, g1, out = sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5]), sys.argv[6]
        with open(out, 'a') as fo:
            def log(x): fo.write(json.dumps(x) + '\n'); fo.flush()
            for g in range(g0, g1): fo.write(json.dumps({'game': g, 'result': sim.play(g, d, c, log)}) + '\n'); fo.flush()
    elif cmd == 'run': run(sys.argv[2], sys.argv[3], sys.argv[4])
    elif cmd == 'runmany': runmany(sys.argv[2].split(','), sys.argv[3], sys.argv[4])
    elif cmd == 'eval': evalk(sys.argv[2], sys.argv[3:])
    elif cmd == 'report':                              # env GAMES=n: only games < n
        report(sys.argv[2], sys.argv[3], sys.argv[4:], int(os.environ['GAMES']) if 'GAMES' in os.environ else None)
