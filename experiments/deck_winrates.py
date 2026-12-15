"""Average first-blind win chance per deck: random deals, each solved with the overlay's settings.

  deck_winrates.py <n per deck> <discards> <out.jsonl> [deals.jsonl]

With deals.jsonl (an earlier output), the same deals are solved again, e.g. with another number of discards.
Env DECKS=Standard,Plasma limits the decks (e.g. DECKS=Standard with 4 discards = the Red deck).

Every deal's value is the solver's re-scored estimate of P(win) when following its advice (an unbiased estimate of
that policy's value), so the mean over deals is the deck's win rate under the overlay, with sampling error from both
the deals and the estimates. Deals already holding a winner count as 1.
"""
import json, os, random, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEVELS = {1: "", 2: "16 16 4096 0 2", 3: "3 4 8 0 1.5  16 8 4096 0 2", 4: "3 4 8 0 1.5  2 4 8 0 1.5  16 4 4096 0 2"}
ENV = {'COND': '1', 'THREADS': '14', 'RACE_BUDGET': '5', 'RESCORE': '-1', 'RESCORE_IN': '4', 'RACE_SH': '1',
       'RACE_CV': '1', 'RACE_ADAPT': '1'}
DECKS = {  # name: (problem file, cards in the deck file, hand size)
    'Standard': ('Standard', 52, 8), 'Painted': ('Standard', 52, 10), 'Abandoned': ('Abandoned', 40, 8),
    'Checkered': ('Checkered', 52, 8), 'Plasma': ('Plasma', 52, 8)}

def solve(prob, H, d):
    env = dict(os.environ); env.update(ENV)
    args = ['./v2', f'cache/{prob}.prob', 'race', str(d)] + LEVELS[d].split() + ['0']
    out = subprocess.run(args, input=f'{H}\n', capture_output=True, text=True, env=env, cwd=ROOT).stdout.split()
    return float(out[1]), (float(out[out.index('se') + 1]) if 'se' in out else 0.0)

if __name__ == '__main__':
    n, d, path = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
    reuse = {(x['deck'], x['deal']): x['H'] for x in map(json.loads, open(sys.argv[4]))} if len(sys.argv) > 4 else {}
    with open(path, 'a') as fo:
        for i in range(n):                                   # decks interleaved, so machine drift hits all alike
            for name, (prob, ncards, hand) in DECKS.items():
                if os.environ.get('DECKS') and name not in os.environ['DECKS'].split(','): continue
                rng = random.Random(f'{name}-{d}-{i}')
                H = reuse.get((name, i)) or sum(1 << c for c in rng.sample(range(ncards), hand))
                t0 = time.time(); v, se = solve(prob, H, d)
                fo.write(json.dumps({'deck': name, 'd': d, 'deal': i, 'H': H, 'v': v, 'se': se, 'wall': time.time() - t0}) + '\n'); fo.flush()
