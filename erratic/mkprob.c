// Erratic deck: build the problem file (.prob) for one concrete deck, in C (the overlay calls this once per run).
//
//   mkprob <out.prob> [types.txt]  <  deck.txt
//
// deck.txt: one card per line, "rank suit" (rank 2..14, suit 0..3 = S H C D), any number of copies per type.
// out.prob: header "n_cards n_edges 3" (rule 3 = target-300 scoring on a multiset deck), one "rank suit chips" line
// per physical card (sorted by rank, then suit; copies of a type adjacent), then one physical edge mask per line.
// types.txt (optional, for testing): the minimal winning type multisets, one per line as "r s r s ...".
//
// Edges are built by brute force from the Balatro rules (a direct port of rules.py `evaluate` / `wins`, which is the
// ground truth): every multiset of <= 5 card types the deck allows is scored; a winner is minimal iff no proper
// sub-multiset wins. Erratic decks allow hands the fixed decks cannot: Five of a Kind, Flush House, Flush Five.
// Each minimal type multiset is then expanded to physical cards (every choice of copies).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

typedef uint64_t u64;
static int chips(int r){ return r <= 10 ? r : (r == 14 ? 11 : 10); }

// Balatro level-1 hands: base chips, base mult.
enum { HC, PAIR, TWOP, TRIPS, STR, FLUSH, FH, QUADS, SF, FIVE, FLHOUSE, FLFIVE };
static const int BASE_C[] = {5, 10, 20, 30, 30, 35, 40, 60, 100, 120, 140, 160};
static const int BASE_M[] = {1, 2, 2, 3, 4, 4, 4, 7, 8, 12, 14, 16};

// Score of 1..5 played cards (ranks r[], suits s[]): chips * mult, exactly as rules.evaluate.
static int score(int n, const int *r, const int *s){
    int cnt[15] = {0}; for (int i = 0; i < n; i++) cnt[r[i]]++;
    int m1 = 0, m2 = 0;                                   // largest and second-largest rank multiplicity
    for (int q = 2; q <= 14; q++){ if (cnt[q] > m1){ m2 = m1; m1 = cnt[q]; } else if (cnt[q] > m2) m2 = cnt[q]; }
    int flush = n == 5; for (int i = 1; i < n; i++) if (s[i] != s[0]) flush = 0;
    int straight = 0;
    if (n == 5 && m1 == 1){ int lo = 15, hi = 0; for (int i = 0; i < 5; i++){ if (r[i] < lo) lo = r[i]; if (r[i] > hi) hi = r[i]; }
        straight = hi - lo == 4 || (cnt[14] && cnt[2] && cnt[3] && cnt[4] && cnt[5]); }
    int h, sc = 0;                                        // sc: chips of the scoring cards
    int all = 0; for (int i = 0; i < n; i++) all += chips(r[i]);
    if (flush && m1 == 5){ h = FLFIVE; sc = all; }
    else if (flush && m1 == 3 && m2 == 2){ h = FLHOUSE; sc = all; }
    else if (m1 == 5){ h = FIVE; sc = all; }
    else if (flush && straight){ h = SF; sc = all; }
    else if (m1 == 4){ h = QUADS; for (int q = 2; q <= 14; q++) if (cnt[q] == 4) sc = 4 * chips(q); }
    else if (m1 == 3 && m2 == 2){ h = FH; sc = all; }
    else if (flush){ h = FLUSH; sc = all; }
    else if (straight){ h = STR; sc = all; }
    else if (m1 == 3){ h = TRIPS; for (int q = 2; q <= 14; q++) if (cnt[q] == 3) sc = 3 * chips(q); }
    else if (m1 == 2 && m2 == 2){ h = TWOP; for (int q = 2; q <= 14; q++) if (cnt[q] == 2) sc += 2 * chips(q); }
    else if (m1 == 2){ h = PAIR; for (int q = 2; q <= 14; q++) if (cnt[q] == 2) sc = 2 * chips(q); }
    else { h = HC; int hi = 0; for (int i = 0; i < n; i++) if (r[i] > hi) hi = r[i]; sc = chips(hi); }
    return (BASE_C[h] + sc) * BASE_M[h];
}

// Types and their copy counts.
static int NTY, TR[64], TS[64], TC[64];
// A type multiset of size <= 5 as a key: sorted type indices, 6 bits each, plus the size in the top bits.
static u64 mkey(int n, const int *t){ u64 k = (u64)n << 60; for (int i = 0; i < n; i++) k |= (u64)(t[i] + 1) << (6 * i); return k; }

// Open-addressing set of minimal-winner keys.
#define SCAP (1 << 22)
static u64 *sset;
static int sset_has(u64 k){ u64 h = (k * 0x9E3779B97F4A7C15ULL) >> 42; for (u64 i = h & (SCAP - 1); sset[i]; i = (i + 1) & (SCAP - 1)) if (sset[i] == k) return 1; return 0; }
static void sset_add(u64 k){ u64 h = (k * 0x9E3779B97F4A7C15ULL) >> 42; u64 i = h & (SCAP - 1); while (sset[i]){ if (sset[i] == k) return; i = (i + 1) & (SCAP - 1); } sset[i] = k; }

static int *medges; static int nmin = 0, capmin = 0;   // minimal type multisets, 5 ints each (-1 padded)

// Is any proper non-empty sub-multiset of t[0..n) a minimal winner?
static int has_min_sub(int n, const int *t){
    for (int mask = 1; mask < (1 << n) - 1; mask++){
        int u[5], k = 0; for (int i = 0; i < n; i++) if (mask >> i & 1) u[k++] = t[i];
        if (sset_has(mkey(k, u))) return 1;
    }
    return 0;
}

// Enumerate multisets of exact size `size`, non-decreasing type indices, within copy counts.
static int cur[5];
static void rec(int size, int pos, int start){
    if (pos == size){
        int r[5], s[5]; for (int i = 0; i < size; i++){ r[i] = TR[cur[i]]; s[i] = TS[cur[i]]; }
        if (score(size, r, s) < 300) return;
        if (has_min_sub(size, cur)) return;
        if (nmin == capmin){ capmin = capmin ? 2 * capmin : 4096; medges = realloc(medges, capmin * 5 * sizeof(int)); }
        for (int i = 0; i < 5; i++) medges[nmin * 5 + i] = i < size ? cur[i] : -1;
        nmin++; return;
    }
    for (int t = start; t < NTY; t++){
        int used = 0; for (int i = 0; i < pos; i++) used += cur[i] == t;
        if (used >= TC[t]) continue;
        cur[pos] = t; rec(size, pos + 1, t);
    }
}

int main(int argc, char **argv){
    if (argc < 2){ fprintf(stderr, "usage: mkprob <out.prob> [types.txt] < deck.txt\n"); return 1; }
    int cnt[15][4] = {{0}}, n = 0, r, s;
    while (scanf("%d %d", &r, &s) == 2){
        if (r < 2 || r > 14 || s < 0 || s > 3){ fprintf(stderr, "bad card %d %d\n", r, s); return 1; }
        cnt[r][s]++; n++; }
    if (n > 64){ fprintf(stderr, "deck has %d cards; at most 64 fit a mask\n", n); return 1; }
    NTY = 0;
    for (int q = 2; q <= 14; q++) for (int u = 0; u < 4; u++) if (cnt[q][u]){ TR[NTY] = q; TS[NTY] = u; TC[NTY] = cnt[q][u]; NTY++; }
    sset = calloc(SCAP, sizeof(u64));
    for (int size = 1; size <= 5; size++){                // by size, so sub-multisets are known before supersets
        int first = nmin; rec(size, 0, 0);
        for (int e = first; e < nmin; e++){ int k = 0; while (k < 5 && medges[e * 5 + k] >= 0) k++; sset_add(mkey(k, medges + e * 5)); }
    }
    // Physical layout: types in order, copies adjacent. first[t] = bit of the first copy of type t.
    int first[64], b = 0; for (int t = 0; t < NTY; t++){ first[t] = b; b += TC[t]; }
    // Expand: for each type of multiplicity k in an edge, every k-subset of its copies.
    u64 *pe = NULL; size_t npe = 0, cappe = 0;
    for (int e = 0; e < nmin; e++){
        int ty[5], mu[5], nt = 0;
        for (int i = 0; i < 5 && medges[e * 5 + i] >= 0; i++){ int t = medges[e * 5 + i];
            if (nt && ty[nt - 1] == t) mu[nt - 1]++; else { ty[nt] = t; mu[nt] = 1; nt++; } }
        // choices per type: all masks over TC[t] copies with popcount mu
        u64 opt[5][16]; int no[5];
        for (int i = 0; i < nt; i++){ no[i] = 0; int c = TC[ty[i]];
            for (int m = 0; m < (1 << c); m++) if (__builtin_popcount(m) == mu[i]) opt[i][no[i]++] = (u64)m << first[ty[i]]; }
        int idx[5] = {0};
        while (1){
            u64 x = 0; for (int i = 0; i < nt; i++) x |= opt[i][idx[i]];
            if (npe == cappe){ cappe = cappe ? 2 * cappe : 65536; pe = realloc(pe, cappe * sizeof(u64)); }
            pe[npe++] = x;
            int i = 0; while (i < nt && ++idx[i] == no[i]){ idx[i] = 0; i++; }
            if (i == nt) break;
        }
    }
    FILE *o = fopen(argv[1], "w"); if (!o){ perror(argv[1]); return 1; }
    fprintf(o, "%d %zu 3\n", n, npe);
    for (int t = 0; t < NTY; t++) for (int c = 0; c < TC[t]; c++) fprintf(o, "%d %d %d\n", TR[t], TS[t], chips(TR[t]));
    for (size_t i = 0; i < npe; i++) fprintf(o, "%llu\n", (unsigned long long)pe[i]);
    fclose(o);
    if (argc > 2){ FILE *f = fopen(argv[2], "w");
        for (int e = 0; e < nmin; e++){ for (int i = 0; i < 5 && medges[e * 5 + i] >= 0; i++){ int t = medges[e * 5 + i]; fprintf(f, "%s%d %d", i ? " " : "", TR[t], TS[t]); } fputc('\n', f); }
        fclose(f); }
    fprintf(stderr, "mkprob: %d cards, %d types, %d minimal type edges, %zu physical edges\n", n, NTY, nmin, npe);
    return 0;
}
