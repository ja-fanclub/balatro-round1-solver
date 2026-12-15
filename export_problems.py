"""Write cache/<deck>.prob for the C solver: header 'n_types n_edges rule', one 'rank suit chips' line
per card type (index = bit position in masks), then one edge mask per line."""
import os
import rules
import hypergraph as hg

os.makedirs(hg.CACHE, exist_ok=True)
for f in (rules.standard, rules.plasma, rules.abandoned):      # Painted uses Standard.prob with 10-card hands
    p = f(); e = hg.edges_for(p)
    with open(os.path.join(hg.CACHE, f"{p.name}.prob"), "w") as o:
        o.write(f"{len(p.types)} {len(e)} {1 if p.plasma else 0}\n")
        for (r, s) in p.types:
            o.write(f"{r} {s} {rules.chips(r)}\n")
        o.write("\n".join(str(sum(1 << i for i in x)) for x in e) + "\n")
    print("wrote", p.name)

# Checkered (26 types x 2 copies) as 52 physical cards in Standard layout: copy c of (rank r, suit s in {S, H})
# is bit 4(r-2) + s + 2c, i.e. the second copies sit in the C / D slots. Header rule 2 = target-300 scoring
# with flush groups {0,2} (spades) and {1,3} (hearts). Edges: the type-multiset edges expanded to physical
# cards. Symmetry: the type-level group (♠<->♥ x S3 on T,J,Q) lifted, times the global copy swap per suit
# (48 elements); per-rank copy swaps are handled analytically in the C solver.
import itertools
import symmetry as sy


def phys(r, s, c):
    return 4 * (r - 2) + s + 2 * c


def export_checkered():
    p = rules.checkered(); e = hg.edges_for(p)
    pe = set()
    for ms in e:
        cnt = {}
        for t in ms: cnt[t] = cnt.get(t, 0) + 1
        opts = []
        for t, k in cnt.items():
            r, s = p.types[t]
            opts.append([[phys(r, s, 0), phys(r, s, 1)]] if k == 2 else [[phys(r, s, 0)], [phys(r, s, 1)]])
        for choice in itertools.product(*opts):
            pe.add(sum(1 << b for part in choice for b in part))
    pe = sorted(pe, key=lambda x: (bin(x).count("1"), x))
    with open(os.path.join(hg.CACHE, "Checkered.prob"), "w") as o:
        o.write(f"52 {len(pe)} 2\n")
        for r in range(2, 15):
            for s in range(4):
                o.write(f"{r} {s} {rules.chips(r)}\n")
        o.write("\n".join(map(str, pe)) + "\n")
    # symmetry group on physical cards
    _, gens = sy.automorphisms(p)
    lifted = []
    for g in gens:
        perm = [0] * 52
        for t, (r, s) in enumerate(p.types):
            r2, s2 = p.types[g[t]]
            for c in (0, 1): perm[phys(r, s, c)] = phys(r2, s2, c)
        lifted.append(tuple(perm))
    for sw in (0, 1):
        perm = list(range(52))
        for r in range(2, 15):
            perm[phys(r, sw, 0)], perm[phys(r, sw, 1)] = phys(r, sw, 1), phys(r, sw, 0)
        lifted.append(tuple(perm))
    el = sy.closure(lifted, 52)
    es = set(pe)
    for g in el:
        assert {sum(1 << g[b] for b in range(52) if x >> b & 1) for x in pe} == es
    with open(os.path.join(hg.CACHE, "Checkered.grp"), "w") as o:
        o.write(f"{len(el)} 52\n" + "\n".join(" ".join(map(str, g)) for g in sorted(el)) + "\n")
    print("wrote Checkered", len(pe), "physical edges, group", len(el))


export_checkered()
