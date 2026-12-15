"""Check erratic/mkprob against the Python ground truth (rules.py + hypergraph.py) on random Erratic decks.

  .venv/bin/python erratic/test_mkprob.py [seeds...]     (default: 0 1 2, whose Python edges are cached)

For each seed: the minimal winning type multisets must be identical, and the physical edges must be exactly the
copy expansions of them (each type of multiplicity k: every k-subset of its copies).
"""
import itertools, os, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
import rules, hypergraph as hg

def check(seed, mk):
    p = rules.erratic(seed)
    py = {tuple(sorted(p.types[i] for i in e)) for e in hg.edges_for(p)}
    with tempfile.TemporaryDirectory() as d:
        deck = ''.join(f'{r} {s}\n' for (r, s), c in sorted(p.deck.items()) for _ in range(c))
        prob, typ = os.path.join(d, 'e.prob'), os.path.join(d, 'e.txt')
        subprocess.run([mk, prob, typ], input=deck, text=True, check=True, capture_output=True)
        c = set()
        for l in open(typ):
            x = list(map(int, l.split())); c.add(tuple(sorted(zip(x[0::2], x[1::2]))))
        lines = open(prob).read().split('\n')
        n, ne, rule = map(int, lines[0].split())
        cards = [tuple(map(int, l.split()[:2])) for l in lines[1:1 + n]]
        phys = {int(l) for l in lines[1 + n:1 + n + ne]}
    assert rule == 3 and n == 52, (rule, n)
    assert c == py, f'seed {seed}: type edges differ: {len(c - py)} extra, {len(py - c)} missing'
    slots = {}
    for i, t in enumerate(cards): slots.setdefault(t, []).append(i)
    want = set()
    for e in py:
        parts = []
        for t, k in itertools.groupby(e):
            parts.append([sum(1 << b for b in sub) for sub in itertools.combinations(slots[t], len(list(k)))])
        for ch in itertools.product(*parts): want.add(sum(ch))
    assert phys == want, f'seed {seed}: physical edges differ'
    print(f'seed {seed}: OK, {len(py)} type edges, {len(phys)} physical edges')

if __name__ == '__main__':
    mk = os.path.join(ROOT, 'erratic', 'mkprob')
    for s in (map(int, sys.argv[1:]) if len(sys.argv) > 1 else (0, 1, 2)): check(s, mk)
