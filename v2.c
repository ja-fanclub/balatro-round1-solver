// Balatro round-1 solver core: single-copy decks (Standard, Painted, Abandoned, Plasma).
// Question: max P(clear the Ante-1 Small Blind with the first hand played), using only discards.
//
// Probability of winning after one draw (K kept, m cards drawn uniformly from deck Rm):
//   P_dp(K,m)   generic rank-sweep DP over all categories at once (CAT = 0x3f); also the see-ahead
//               bound P_dp(K, m+5). Used for final hands of >= 10 cards (Painted) and as the reference.
//   P_dp1(K,m)  the same DP specialised to <= 1 explicitly tracked suit (all cached category terms).
//   P_ie(K,m)   exact inclusion-exclusion over disjoint flush events: P(U) + sum_s [P(F_s u U) - P(U)],
//               every term memoised by catP (key = exactly what the term depends on).
//   P_dfs(K,m)  independent-set counting (the original method); cross-check and small draws.
// Last decision layer:
//   V1(H,R)     exact max over keeps: junk-keep dominance, union-bound ordering (max-heap), catUB pruning.
//   set_state   builds the edge tables V1 needs; set_state_inc is the incremental version used inside
//               one action's exhaustive enumeration.
// Two discards:
//   exact_chance  exact E_X V1 over draw orbits (symmetry group), forked over THREADS workers.
//   exact2        exact solve: actions in p0 order, pruned by catUB(m+5) and the see-ahead bound.
//   exact2_cert   (env CERT=delta) betting-certified pruning of actions; the chosen value is still exact.
// Any number of discards (approximate):
//   race        p0 shortlist + successive halving with common random numbers (env COND=1: conditional).
//
// Every DP value is an integer count of card subsets (< 2^53) until the final division, so results do
// not depend on summation order. Global state: not thread-safe; parallelism is fork-based.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <inttypes.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/mman.h>
#ifdef __BMI2__
#include <immintrin.h>
#endif

typedef uint64_t u64;
typedef unsigned __int128 u128;
static double now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + 1e-9 * t.tv_nsec; }

static int NT, NE, RULE;                 // RULE 0: target 300; RULE 1: Plasma
static int byRS[15][4];
#ifdef ERRATIC
static u64 RSM[15][4];                     // Erratic (v2e): mask of all copies of type (rank, suit)
#endif
// Flush groups as suit masks. One group per suit, except Checkered (.prob rule 2): its second copies of S and H
// sit in the C and D slots, so the groups are {0,2} and {1,3}. All flush logic counts cards per group.
static int GROUPS = 0, NGRP = 4, GM[4] = {1, 2, 4, 8};
static u64 SMASK[4];                       // card mask of each flush group
static int RSH[15], NIB = 0;                // NIB: every rank's cards are one nibble, suit s = bit s (all .prob files); RSH[r] = shift
static u64 *E;
static u64 *EL; static int NEL;                // edge list scanned by set_state (all edges, or a per-action subset)
static double Cb[80][80];
static int chipOf(int r){ return r <= 10 ? r : (r == 14 ? 11 : 10); }
static int pc(u64 x){ return __builtin_popcountll(x); }

static void load(const char *path){
    FILE *f = fopen(path, "r"); if (!f){ perror(path); exit(1); }
    if (fscanf(f, "%d %d %d", &NT, &NE, &RULE) != 3) exit(1);
#ifdef ERRATIC
    if (RULE != 3){ fprintf(stderr, "v2e reads Erratic problems only (rule 3, from erratic/mkprob)\n"); exit(1); }
    RULE = 0;
#endif
    if (RULE == 2){ RULE = 0; GROUPS = 1; NGRP = 2; GM[0] = 5; GM[1] = 10; GM[2] = GM[3] = 0; }
    memset(byRS, -1, sizeof byRS);
    for (int i = 0; i < NT; i++){ int r, s, c; if (fscanf(f, "%d %d %d", &r, &s, &c) != 3) exit(1);
        byRS[r][s] = i;
#ifdef ERRATIC
        RSM[r][s] |= 1ULL << i;
#endif
        }
    { int k = 0; NIB = 1;
      for (int r = 2; r <= 14; r++){ int any = 0; for (int s = 0; s < 4; s++) if (byRS[r][s] >= 0) any = 1;
          RSH[r] = any ? 4 * k : -1;
          for (int s = 0; s < 4; s++) if (any && byRS[r][s] != 4 * k + s) NIB = 0;
          k += any; } }
    for (int i = 0; i < NT; i++) for (int g = 0; g < 4; g++) for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++)
        if (byRS[r][s] == i && (GM[g] >> s & 1)) SMASK[g] |= 1ULL << i;
#ifdef ERRATIC
    // Multiset deck: no nibble layout, no byRS; flush groups are the suits (masks of all their copies).
    memset(byRS, -1, sizeof byRS); NIB = 0;
    for (int s = 0; s < 4; s++){ SMASK[s] = 0; for (int r = 2; r <= 14; r++) SMASK[s] |= RSM[r][s]; }
    for (int r = 2; r <= 14; r++){ int t = 0; for (int s = 0; s < 4; s++){ t += pc(RSM[r][s]);
        if (pc(RSM[r][s]) > 7){ fprintf(stderr, "v2e: more than 7 copies of one card\n"); exit(1); } }
        if (t > 15){ fprintf(stderr, "v2e: more than 15 cards of one rank\n"); exit(1); } }
#endif
    E = malloc(NE * sizeof(u64));
    for (int i = 0; i < NE; i++) if (fscanf(f, "%" SCNu64, &E[i]) != 1) exit(1);
    EL = E; NEL = NE;
    fclose(f);
    for (int n = 0; n < 80; n++){ Cb[n][0] = 1; for (int k = 1; k < 80; k++) Cb[n][k] = (k > n) ? 0 : Cb[n-1][k-1] + Cb[n-1][k]; }
}
static double binom(int n, int k){ return (k < 0 || n < 0 || k > n) ? 0 : Cb[n][k]; }

// ======================================================================= rank-sweep DP
typedef struct { int drawn, grun, anyA, bt, bp, cnt[4], sum[4], run[4], hA[4]; } St;

static u128 pack(const St *s){
    u128 k = (u128)s->drawn | ((u128)s->grun << 4) | ((u128)s->anyA << 7) | ((u128)s->bt << 8) | ((u128)s->bp << 12);
    for (int i = 0; i < 4; i++){
        u128 x = (u128)s->cnt[i] | ((u128)s->sum[i] << 3) | ((u128)s->run[i] << 9) | ((u128)s->hA[i] << 12);
        k |= x << (16 + 13*i);
    }
    return k;
}
static void unpack(u128 k, St *s){
    s->drawn = (int)(k & 15); s->grun = (int)((k >> 4) & 7); s->anyA = (int)((k >> 7) & 1);
    s->bt = (int)((k >> 8) & 15); s->bp = (int)((k >> 12) & 15);
    for (int i = 0; i < 4; i++){ u64 x = (u64)(k >> (16 + 13*i)) & 0x1fff;
        s->cnt[i] = x & 7; s->sum[i] = (x >> 3) & 63; s->run[i] = (x >> 9) & 7; s->hA[i] = (x >> 12) & 1; }
}

#define HCAP (1 << 21)
typedef struct { u128 key[HCAP]; double val[HCAP]; unsigned char used[HCAP]; int list[HCAP]; int n; } HT;
static HT HA, HB;
static void ht_clear(HT *h){ for (int i = 0; i < h->n; i++) h->used[h->list[i]] = 0; h->n = 0; }
static unsigned HMASK = (1 << 13) - 1;        // active capacity: small tables stay in cache
static void ht_add(HT *h, u128 k, double v){
    u64 x = (u64)k * 0x9E3779B97F4A7C15ULL ^ (u64)(k >> 64) * 0xC2B2AE3D27D4EB4FULL;
    unsigned i = (unsigned)(x >> 40) & HMASK;
    while (h->used[i]){ if (h->key[i] == k){ h->val[i] += v; return; } i = (i + 1) & HMASK; }
    h->used[i] = 1; h->key[i] = k; h->val[i] = v; h->list[h->n++] = i;
    if (h->n > (int)(HMASK + 1) * 3 / 4){ fprintf(stderr, "hash table full\n"); exit(2); }
}

static u64 Rm;   // current remaining deck
static int Ncur;
long long dp_states = 0;

static int CAT = 0x3f;            // bits 0-3: flush/SF in suit s; bit 4: rank hands (FH, quads, trips, two pair); bit 5: straights
static inline __attribute__((always_inline)) double P_dp_t(const int RU, const int useRank, const int useStr, u64 K, int m){
    if (m > Ncur) return 0;
    int kmask[15] = {0}, rmask[15] = {0};
    for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++){ int t = byRS[r][s]; if (t < 0) continue;
        if (K >> t & 1) kmask[r] |= 1 << s; else if (Rm >> t & 1) rmask[r] |= 1 << s; }
    int Kb[4][16], Rb[4][16], Rall[16];      // cards at ranks strictly below r
    for (int s = 0; s < 4; s++){ Kb[s][2] = Rb[s][2] = 0; }
    Rall[2] = 0;
    for (int r = 3; r <= 15; r++){ for (int s = 0; s < 4; s++){       // s = flush group
            Kb[s][r] = Kb[s][r-1] + pc(kmask[r-1] & GM[s]); Rb[s][r] = Rb[s][r-1] + pc(rmask[r-1] & GM[s]); }
        Rall[r] = Rall[r-1] + pc(rmask[r-1]); }
    // Explicit suits (EXP) are enumerated card by card; cards of other suits are either counted per
    // rank (they still matter for rank/straight categories) or, if nothing they could affect is
    // tracked, lumped into one blank pool. Bit 6 of CAT disables these shortcuts (for testing).
    int GEXP = 0; for (int g = 0; g < 4; g++) if (CAT >> g & 1) GEXP |= GM[g];
    int EXP = (CAT & 0x40) ? 15 : GEXP;
    int othersCount = !(CAT & 0x40) && (CAT & 0x30) && EXP != 15;
    if (!othersCount && EXP != 15){
        int other = 0;
        for (int r = 2; r <= 14; r++){ other += pc(rmask[r] & ~EXP); }
        for (int r = 2; r <= 15; r++){ int t = other; for (int q = 0; q < 4; q++) if (CAT >> q & 1) t += Rb[q][r]; Rall[r] = t; }
    }
    int availO[15], rmE[15];
    for (int r = 2; r <= 14; r++){ rmE[r] = rmask[r] & EXP; availO[r] = othersCount ? pc(rmask[r] & ~EXP) : 0; }
    HT *cur = &HA, *nxt = &HB; ht_clear(cur); ht_clear(nxt);
    HMASK = m <= 5 ? (1 << 14) - 1 : (m <= 7 ? (1 << 18) - 1 : HCAP - 1);
    St z; memset(&z, 0, sizeof z); ht_add(cur, pack(&z), 1.0);
    double win = 0;
    for (int r = 14; r >= 2; r--){
        int ch = chipOf(r), cf = r > 2 ? chipOf(r-1) : 0;
        for (int it = 0; it < cur->n; it++){
            int slot = cur->list[it]; double w = cur->val[slot]; St st; unpack(cur->key[slot], &st);
            int left = m - st.drawn;
            int sub = rmE[r], kk = 0;                 // sub: explicit cards drawn; kk: other-suit cards drawn
            while (1){
                int k = pc(sub) + kk;
                double wk = availO[r] ? w * binom(availO[r], kk) : w;
                if (k <= left){
                    St ns = st; ns.drawn += k;
                    int pres = kmask[r] | sub, c = pc(kmask[r]) + k, won = 0;
                    if (RU == 0){
                        if (useRank){
                        if (c >= 4) won = 1;
                        if (c >= 3 && ns.bp && 3*ch + 2*ns.bp >= 35) won = 1;
                        if (c >= 2 && ns.bt && 3*ns.bt + 2*ch >= 35) won = 1;
                        if (c >= 3 && ch > ns.bt) ns.bt = ch;
                        if (c >= 2 && ch > ns.bp) ns.bp = ch;
                        }
                        if (useStr && r >= 8){ ns.grun = c ? ns.grun + 1 : 0; if (ns.grun >= 5) won = 1; }
                        for (int s = 0; s < 4; s++){
                            if (!(CAT >> s & 1)) continue;
                            int pg = pc(pres & GM[s]);              // cards of group s at this rank
                            if (pg){
                                for (int q = 0; q < pg; q++) if (ns.cnt[s] < 5){
                                    if (ns.cnt[s] == 4){ if (ns.sum[s] + ch >= 40) won = 1; ns.cnt[s] = 5; ns.sum[s] = 0; }
                                    else { ns.cnt[s]++; if (ns.sum[s] < 63) ns.sum[s] += ch; }
                                }
                                if (r <= 9){ ns.run[s]++; if (ns.run[s] >= 5) won = 1; }   // SFs with high >= T are flushes with S>=40
                                if (r == 14) ns.hA[s] = 1;
                                if (r == 2 && ns.run[s] >= 4 && ns.hA[s]) won = 1;          // A-2-3-4-5 suited
                            } else if (r <= 9) ns.run[s] = 0;
                        }
                    } else {
                        if (useRank){
                        if (c >= 4) won = 1;
                        if (c >= 3 && (ch >= 6 || ns.bp)) won = 1;                  // trips S>=16, or full house
                        if (c >= 2 && ns.bt) won = 1;                                // full house
                        if (c >= 2 && ns.bp && ns.bp + ch >= 14) won = 1;            // two pair S>=27
                        if (c >= 3 && ch > ns.bt) ns.bt = ch;
                        if (c >= 2 && ch > ns.bp) ns.bp = ch;
                        }
                        if (useStr){
                        ns.grun = c ? ns.grun + 1 : 0; if (ns.grun >= 5) won = 1;    // any straight
                        if (r == 14 && c) ns.anyA = 1;
                        if (r == 2 && ns.grun >= 4 && ns.anyA) won = 1;
                        }
                        for (int s = 0; s < 4; s++) if (CAT >> s & 1) for (int q = pc(pres & GM[s]); q > 0; q--) if (ns.cnt[s] < 5 && ++ns.cnt[s] == 5) won = 1;  // any flush
                    }
                    if (won){ win += wk * binom(Rall[r], left - k); }
                    else {
                        int rem = m - ns.drawn;
                        if (rem <= Rall[r] && r > 2){
                            for (int s = 0; s < 4; s++){
                                int fut = Kb[s][r] + (rem < Rb[s][r] ? rem : Rb[s][r]);
                                if (!(CAT >> s & 1)) continue;
                                if (RU == 0){
                                    if (ns.cnt[s] < 5 && ns.cnt[s] + fut < 5){ ns.cnt[s] = 5; }
                                    if (ns.cnt[s] < 5 && ns.sum[s] < 63){
                                        int need = 5 - ns.cnt[s];
                                        if (ns.sum[s] + need * cf < 40) ns.cnt[s] = 5;          // top-5 sum can't reach 40
                                        else if (ns.sum[s] + need * 2 >= 40) ns.sum[s] = 63;    // any 5th..: always >= 40
                                    }
                                    if (ns.cnt[s] == 5) ns.sum[s] = 0;
                                    if (!(ns.hA[s] && (r > 5 ? fut >= 4 : (ns.run[s] >= 6 - r && fut >= r - 2)))) ns.hA[s] = 0;   // wheel still reachable?
                                    if (ns.run[s] + fut < (ns.hA[s] ? 4 : 5)) ns.run[s] = 0;   // A-low needs only 4 more
                                } else if (ns.cnt[s] + fut < 5) ns.cnt[s] = 5;
                            }
                            if (RU == 0){
                                if (r <= 8) ns.grun = 0;
                                if (ns.bp && 3*cf + 2*ns.bp < 35) ns.bp = 0;
                                if (ns.bt && 3*ns.bt + 2*cf < 35) ns.bt = 0;
                            }
                            ht_add(nxt, pack(&ns), wk);
                        }
                    }
                }
                if (++kk <= availO[r]) continue;
                kk = 0;
                if (sub == 0) break;
                sub = (sub - 1) & rmE[r];
            }
        }
        dp_states += cur->n;
        HT *t = cur; cur = nxt; nxt = t; ht_clear(nxt);
    }
    return win / binom(Ncur, m);
}
// Round 8: one clone per (RULE, rank hands tracked, straights tracked), constants folded.
#define PDP_CLONE(RU, UR, US) static double P_dp_##RU##UR##US(u64 K, int m){ return P_dp_t(RU, UR, US, K, m); }
PDP_CLONE(0,0,0) PDP_CLONE(0,0,1) PDP_CLONE(0,1,0) PDP_CLONE(0,1,1) PDP_CLONE(1,0,0) PDP_CLONE(1,0,1) PDP_CLONE(1,1,0) PDP_CLONE(1,1,1)
#ifdef ERRATIC
static double P_dp_err(u64 K, int m);
#endif
static double P_dp(u64 K, int m){
#ifdef ERRATIC
    return P_dp_err(K, m);
#endif
    static double (*const T[2][4])(u64, int) = {{P_dp_000, P_dp_001, P_dp_010, P_dp_011}, {P_dp_100, P_dp_101, P_dp_110, P_dp_111}};
    return T[RULE != 0][(CAT >> 4 & 1) * 2 + (CAT >> 5 & 1)](K, m); }


// ---- P_dp1: same DP as P_dp, specialised for at most one explicitly tracked suit (all cached categories).
// State packed in 29 bits: drawn 4 | grun 3 | anyA 1 | bt 4 | bp 4 | cnt 3 | sum 6 | run 3 | hA 1.
// Hash table: one 64-bit slot per probe (generation 17 | dense index 18 | key 29); states live densely in key/val
// in insertion order, so the sweep reads them sequentially (same order as the old slot list: bit-identical sums).
#define H1CAP (1 << 18)
#ifdef ERRATIC                                 // Erratic: 3 more state bits (Flush House), so 32-bit keys
#define H1KB 32
#define H1GENSH 50
#else
#define H1KB 29
#define H1GENSH 47
#endif
typedef struct { uint64_t slot[H1CAP]; uint32_t key[H1CAP]; double val[H1CAP]; int n; uint32_t gen; } HT1;
static HT1 H1A, H1B; static unsigned H1MASK;
static inline void h1_reset(HT1 *h){ h->n = 0; if (++h->gen >= (1u << (64 - H1GENSH))){ memset(h->slot, 0, sizeof h->slot); h->gen = 1; } }
static inline void h1_add(HT1 *h, uint32_t k, double v){
    unsigned i = (unsigned)((k * 0x9E3779B1u) >> 12) & H1MASK;
    const uint64_t want = (uint64_t)h->gen << H1GENSH | k;
    for (;;){
        uint64_t t = h->slot[i] ^ want;
        if (t >> H1GENSH) break;                                   // empty (older generation)
        if (!(t & ((1ULL << H1KB) - 1))){ h->val[(unsigned)(t >> H1KB) & (H1CAP - 1)] += v; return; }
        i = (i + 1) & H1MASK;
    }
    int n = h->n++;
    h->slot[i] = want | (uint64_t)n << H1KB; h->key[n] = k; h->val[n] = v;
    if (h->n > (int)(H1MASK + 1) * 3 / 4){ fprintf(stderr, "hash1 table full\n"); exit(2); }
}
#define PK1(dr,gr,aA,bt,bp,cn,su,ru,ha) ((uint32_t)(dr) | (uint32_t)(gr) << 4 | (uint32_t)(aA) << 7 | (uint32_t)(bt) << 8 | (uint32_t)(bp) << 12 | (uint32_t)(cn) << 16 | (uint32_t)(su) << 19 | (uint32_t)(ru) << 25 | (uint32_t)(ha) << 28)
// Per-call context of P_dp1 (indexed by rank), shared by the forward sweep and the suffix memo.
static int D1_ch[16], D1_cf[16], D1_kr[16], D1_kS[16], D1_rS[16], D1_aO[16], D1_Kb[16], D1_Rb[16], D1_Rall[16];
static int D1_useRank, D1_useStr, D1_sx, D1_flags; static u128 D1_desc[16];
// Canonical bt/bp after rank r (future ranks 2..r-1), deck-independent. bp (bt) only ever enters a win test that is
// monotone in it, per future rank q: RULE 0 trips at q win iff 3*chip(q)+2*bp >= 35, pair at q wins iff
// 3*bt+2*chip(q) >= 35; RULE 1 pair at q wins iff bp+chip(q) >= 14 (and trips with any bp != 0, any pair with any
// bt != 0). Let T(b) = set of future ranks where b passes. T(max(b,c)) = T(b) u T(c) (monotone), so two values
// with the same T over the remaining ranks stay equivalent forever: map b to the smallest b' with T(b') = T(b)
// (0 when T is empty; RULE 1 bp keeps b' >= 1 since bp != 0 itself matters). E.g. RULE 0 bp 10 == bp 11.
static unsigned char D1C0P[16][16], D1C0T[16][16], D1C1P[16][16];
static void dp1_tabs(void){
    static int done = 0; if (done) return; done = 1;
    for (int r = 0; r < 16; r++){
        unsigned pm[16], tm[16], qm[16];
        for (int b = 0; b < 16; b++){
            pm[b] = tm[b] = qm[b] = 0;
            if (b) for (int q = 2; q < r && q <= 14; q++){ int c = chipOf(q);
                if (3*c + 2*b >= 35) pm[b] |= 1u << q;
                if (3*b + 2*c >= 35) tm[b] |= 1u << q;
                if (b + c >= 14) qm[b] |= 1u << q; }
        }
        for (int b = 0; b < 16; b++){
            D1C0P[r][b] = (unsigned char)(!pm[b] ? 0 : (b > 1 && pm[b-1] == pm[b]) ? D1C0P[r][b-1] : b);
            D1C0T[r][b] = (unsigned char)(!tm[b] ? 0 : (b > 1 && tm[b-1] == tm[b]) ? D1C0T[r][b-1] : b);
            D1C1P[r][b] = (unsigned char)(!b ? 0 : (b > 1 && qm[b-1] == qm[b]) ? D1C1P[r][b-1] : b);
        }
    }
}
// RULE 1 per-call tables, indexed by the rank r just processed (they look only at ranks < r, all of which are in the
// memo key D1_desc[r] / D1_flags, so canonical keys stay valid across calls).
//  D1P/D1T[r][b]: canonical bp/bt. RULE 1 tests per future rank q: pair at q with bp+chip(q) >= 14, trips at q with
//    bp != 0, pair at q with bt != 0, counted only if q holds enough cards (kept + deck). T(b) = set of tests b passes;
//    T monotone, so map b to the smallest b' with T(b') = T(b) (0 when empty).
//  D1_sN[r][j]: ranks r-1..r-j all hold a card (and are >= 2) ? number of them with no kept card : 99.
//  D1_wN[r]: same for ranks min(r-1,5)..2 (wheel).
static unsigned char D1P[16][16], D1T[16][16], D1_sN[16][6], D1_wN[16];
// One transition at rank r: state key (drawn field = cards drawn so far), e cards of the tracked group and kk
// other cards drawn at r, m draws in total. Returns 1 = won, -1 = dead (can't complete), 0 = new state in *nk.
// Round 8: written over constant (RU = RULE, useRank, useStr, sx >= 0) so that each of the specialised clones of
// sufW and the forward sweep below compiles to straight-line code for its category and deck rule.
static inline __attribute__((always_inline)) int dp1_step_t(const int RU, const int useRank, const int useStr, const int sxOn,
                                                         int r, uint32_t key, int e, int kk, int m, uint32_t *nk){
    const int ch = D1_ch[r], cf = D1_cf[r], sx = sxOn ? 0 : -1;
    int k = e + kk, nd = (int)(key & 15) + k, c = D1_kr[r] + k, won = 0, pres = D1_kS[r] + e;
    int gr = key >> 4 & 7, aA = key >> 7 & 1, bt = key >> 8 & 15, bp = key >> 12 & 15;
    int cnt = key >> 16 & 7, sum = key >> 19 & 63, run = key >> 25 & 7, hA = key >> 28 & 1;
#ifdef ERRATIC
    int ft = key >> 29 & 1, fp = key >> 30 & 3;     // Flush House: suited triple seen, ranks with a suited pair (0-2)
#endif
    if (RU == 0){
        if (useRank){
            if (c >= 4) won = 1;
            if (c >= 3 && bp && 3*ch + 2*bp >= 35) won = 1;
            if (c >= 2 && bt && 3*bt + 2*ch >= 35) won = 1;
            if (c >= 3 && ch > bt) bt = ch;
            if (c >= 2 && ch > bp) bp = ch;
        }
        if (useStr && r >= 8){ gr = c ? gr + 1 : 0; if (gr >= 5) won = 1; }
        if (sx >= 0){
            if (pres){
                for (int q = 0; q < pres; q++) if (cnt < 5){
                    if (cnt == 4){ if (sum + ch >= 40) won = 1; cnt = 5; sum = 0; }
                    else { cnt++; if (sum < 63) sum += ch; }
                }
                if (r <= 9){ run++; if (run >= 5) won = 1; }
                if (r == 14) hA = 1;
                if (r == 2 && run >= 4 && hA) won = 1;
#ifdef ERRATIC
                if (pres >= 2){ if (fp < 2) fp++; if (pres >= 3) ft = 1; if (ft && fp >= 2) won = 1; }
#endif
            } else if (r <= 9) run = 0;
        }
    } else {
        if (useRank){
            if (c >= 4) won = 1;
            if (c >= 3 && (ch >= 6 || bp)) won = 1;
            if (c >= 2 && bt) won = 1;
            if (c >= 2 && bp && bp + ch >= 14) won = 1;
            if (c >= 3 && ch > bt) bt = ch;
            if (c >= 2 && ch > bp) bp = ch;
        }
        if (useStr){
            gr = c ? gr + 1 : 0; if (gr >= 5) won = 1;
            if (r == 14 && c) aA = 1;
            if (r == 2 && gr >= 4 && aA) won = 1;
        }
        if (sx >= 0) for (int q = 0; q < pres; q++) if (cnt < 5 && ++cnt == 5) won = 1;
    }
    if (won) return 1;
    int rem = m - nd;
    if (!(rem <= D1_Rall[r] && r > 2)) return -1;
    if (sx >= 0){
        int fut = D1_Kb[r] + (rem < D1_Rb[r] ? rem : D1_Rb[r]);
        if (RU == 0){
            if (cnt < 5 && cnt + fut < 5) cnt = 5;
            if (cnt < 5 && sum < 63){
                int need = 5 - cnt;
                if (sum + need * cf < 40) cnt = 5;
                else if (sum + need * 2 >= 40) sum = 63;
            }
            if (cnt == 5) sum = 0;
            if (!(hA && (r > 5 ? fut >= 4 : (run >= 6 - r && fut >= r - 2)))) hA = 0;
            if (run + fut < (hA ? 4 : 5)) run = 0;
        } else if (cnt + fut < 5) cnt = 5;
    }
    if (RU == 0){
        // Straights count only ranks >= 8; gr can still reach 5 only if gr + (r-8) >= 5. Otherwise the current run
        // can never win, and neither can gr = 0 (it would need 5 more ranks), so they agree on every future: gr = 0.
        if (r <= 8 || gr + r - 8 < 5) gr = 0;
        if (useRank){ bp = D1C0P[r][bp]; bt = D1C0T[r][bt]; }     // subsumes the old cf zeroing (T empty)
    } else {
        // RULE 1 (C2): deck-aware tables built per call in P_dp1 (they read only ranks < r, all in the memo key).
        if (useRank){ bp = D1P[r][bp]; bt = D1T[r][bt]; }
        if (useStr){
            // aA only feeds the wheel (rank 2 with gr >= 4): needs ranks min(r-1,5)..2 present and affordable, and for
            // r <= 5 the current run itself must reach length 4 at rank 2.
            if (aA && !(D1_wN[r] <= rem && (r > 5 || gr + r - 2 >= 4))) aA = 0;
            // gr matters only if the current run can still win: straight (sN) or, for r <= 5, the wheel (aA kept above).
            if (gr && D1_sN[r][5 - gr] > rem && !(aA && r <= 5)) gr = 0;
        }
    }
#ifdef ERRATIC
    *nk = PK1(nd, gr, aA, bt, bp, cnt, sum, run, hA) | (uint32_t)ft << 29 | (uint32_t)fp << 30; return 0;
#else
    *nk = PK1(nd, gr, aA, bt, bp, cnt, sum, run, hA); return 0;
#endif
}
// Suffix memo (categories that track ranks, i.e. Rall is rank-local). W(r, state, left) = number of ways to draw
// `left` more cards from ranks <= r that win, starting at rank r in `state`. It depends only on the state, left,
// and the per-rank card counts at ranks <= r (D1_desc[r]: kept, kept in group, group deck, other deck; 10 bits
// per rank), so it is shared across calls. Integer counts: bit-identical to the forward sweep (see section 3).
// The context (D1_flags, r, D1_desc[r]) is interned once per P_dp1 call to a small id (exact: distinct contexts
// get distinct ids; the id table and the memo are cleared together), so the memo key is 64 bits:
// id << 29 | state | left, and an entry {key, val} is one 16-byte record (key 0 = empty, ids start at 1).
static int SUFCUT = 8;                              // env SUFCUT: memo below this rank (0 = off)
#ifndef SUFCAP
#define SUFCAP (1 << 16)                  // round 8: 2^16 measured 8-14% faster than 2^20 (fewer cache misses and page faults)
#endif
#define SCTXCAP (1 << 15)
typedef struct { u64 key; double val; } SufE;
static SufE *smemo; static int sfill = 0;
static u128 sctx_key[SCTXCAP]; static uint32_t sctx_id[SCTXCAP]; static uint32_t sctx_n = 0; static u64 D1_ctx[16];
long long suf_calls = 0, suf_miss = 0;
static inline __attribute__((always_inline)) double sufW_t(const int RU, const int UR, const int US, const int SX,
                                                          double (*self)(int, uint32_t, int), int r, uint32_t st, int left){
    const u64 key = D1_ctx[r] | st | (uint32_t)left;
    const unsigned h = (unsigned)((key * 0x9E3779B97F4A7C15ULL) >> 40) & (SUFCAP - 1);
    suf_calls++;
    for (unsigned i = h; smemo[i].key; i = (i + 1) & (SUFCAP - 1)) if (smemo[i].key == key) return smemo[i].val;
    suf_miss++;
    double tot = 0; const int rS = D1_rS[r], aO = D1_aO[r];
    for (int e = rS; e >= 0; e--) for (int kk = 0; kk <= aO; kk++){
        int k = e + kk; if (k > left) break;
        double wk = aO ? Cb[aO][kk] : 1; if (rS > 1) wk *= Cb[rS][e];
        uint32_t nk; int sres = dp1_step_t(RU, UR, US, SX, r, st, e, kk, left, &nk);
        if (sres > 0) tot += wk * binom(D1_Rall[r], left - k);
        else if (sres == 0) tot += wk * self(r - 1, nk & ~15u, left - k);
    }
    if (sfill > SUFCAP * 0.7){ memset(smemo, 0, SUFCAP * sizeof *smemo); sfill = 0; }
    unsigned i = h; while (smemo[i].key) i = (i + 1) & (SUFCAP - 1);
    smemo[i].key = key; smemo[i].val = tot; sfill++;
    return tot;
}
// Forward sweep over ranks 14 .. cut+1 (one clone per category and rule, like sufW).
static inline __attribute__((always_inline)) double fwd_t(const int RU, const int UR, const int US, const int SX,
                                                        HT1 **pcur, HT1 **pnxt, int m, int cut){
    HT1 *cur = *pcur, *nxt = *pnxt; double win = 0; const int *Rall = D1_Rall;
    for (int r = 14; r > (cut > 1 ? cut : 1); r--){
        const int rS = D1_rS[r], aO = D1_aO[r], n = cur->n;
        const uint32_t *ck = cur->key; const double *cv = cur->val;
        for (int it = 0; it < n; it++){
            double w = cv[it]; uint32_t key = ck[it];
            int left = m - (int)(key & 15);
            for (int e = rS; e >= 0; e--){                          // e: explicit cards drawn (0-2)
                for (int kk = 0; kk <= aO; kk++){
                    int k = e + kk; if (k > left) break;
                    double wk = aO ? w * Cb[aO][kk] : w;
                    if (rS > 1) wk *= Cb[rS][e];
                    uint32_t nk; int sres = dp1_step_t(RU, UR, US, SX, r, key, e, kk, m, &nk);
                    if (sres > 0) win += wk * binom(Rall[r], left - k);
                    else if (sres == 0) h1_add(nxt, nk, wk);
                }
            }
        }
        dp_states += n;
        HT1 *t = cur; cur = nxt; nxt = t; h1_reset(nxt);
    }
    *pcur = cur; *pnxt = nxt; return win;
}
typedef double (*SufFn)(int, uint32_t, int);
typedef double (*FwdFn)(HT1 **, HT1 **, int, int);
#define DP1_CLONE(RU, UR, US, SX) \
    static double sufW_##RU##UR##US##SX(int r, uint32_t st, int left){ return sufW_t(RU, UR, US, SX, sufW_##RU##UR##US##SX, r, st, left); } \
    static double fwd_##RU##UR##US##SX(HT1 **a, HT1 **b, int m, int cut){ return fwd_t(RU, UR, US, SX, a, b, m, cut); }
#define DP1_CLONES(RU) DP1_CLONE(RU,0,0,0) DP1_CLONE(RU,0,0,1) DP1_CLONE(RU,0,1,0) DP1_CLONE(RU,0,1,1) \
                       DP1_CLONE(RU,1,0,0) DP1_CLONE(RU,1,0,1) DP1_CLONE(RU,1,1,0) DP1_CLONE(RU,1,1,1)
DP1_CLONES(0) DP1_CLONES(1)
#define DP1_ROW(RU) {sufW_##RU##000, sufW_##RU##001, sufW_##RU##010, sufW_##RU##011, sufW_##RU##100, sufW_##RU##101, sufW_##RU##110, sufW_##RU##111}
#define DP1_FROW(RU) {fwd_##RU##000, fwd_##RU##001, fwd_##RU##010, fwd_##RU##011, fwd_##RU##100, fwd_##RU##101, fwd_##RU##110, fwd_##RU##111}
static const SufFn SUF_TAB[2][8] = {DP1_ROW(0), DP1_ROW(1)};
static const FwdFn FWD_TAB[2][8] = {DP1_FROW(0), DP1_FROW(1)};
static double P_dp1(u64 K, int m){
    if (m > Ncur) return 0;
    dp1_tabs();
    const int useRank = CAT >> 4 & 1, useStr = CAT >> 5 & 1;
    const int sx = (CAT & 15) ? __builtin_ctz(CAT & 15) : -1, EXP = sx >= 0 ? GM[sx] : 0;   // EXP: suits of the tracked group
#ifdef ERRATIC
    // Per rank: kept (all, of the group), deck (all, of the group, other suits), from the copy masks.
    int eKA[15] = {0}, eKE[15] = {0}, eRA[15] = {0}, eRE[15] = {0};
    for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++){ int k = pc(K & RSM[r][s]), d = pc(Rm & ~K & RSM[r][s]);
        eKA[r] += k; eRA[r] += d; if (EXP >> s & 1){ eKE[r] += k; eRE[r] += d; } }
#define D1KA(r) eKA[r]
#define D1KE(r) eKE[r]
#define D1RA(r) eRA[r]
#define D1RE(r) eRE[r]
#define D1RO(r) (eRA[r] - eRE[r])
#else
    int kmask[15] = {0}, rmask[15] = {0};
    for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++){ int t = byRS[r][s]; if (t < 0) continue;
        if (K >> t & 1) kmask[r] |= 1 << s; else if (Rm >> t & 1) rmask[r] |= 1 << s; }
#define D1KA(r) pc(kmask[r])
#define D1KE(r) pc(kmask[r] & EXP)
#define D1RA(r) pc(rmask[r])
#define D1RE(r) pc(rmask[r] & EXP)
#define D1RO(r) pc(rmask[r] & ~EXP)
#endif
    int *Kb = D1_Kb, *Rb = D1_Rb, *Rall = D1_Rall;
    Kb[2] = Rb[2] = 0; Rall[2] = 0;
    for (int r = 3; r <= 15; r++){
        Kb[r] = Kb[r-1] + D1KE(r-1); Rb[r] = Rb[r-1] + D1RE(r-1);
        Rall[r] = Rall[r-1] + D1RA(r-1); }
    int othersCount = (CAT & 0x30) != 0;
    if (!othersCount){
        int other = 0; for (int r = 2; r <= 14; r++) other += D1RO(r);
        for (int r = 2; r <= 15; r++) Rall[r] = other + Rb[r];
    }
    D1_useRank = useRank; D1_useStr = useStr; D1_sx = sx;
    for (int r = 2; r <= 14; r++){
        D1_ch[r] = chipOf(r); D1_cf[r] = r > 2 ? chipOf(r-1) : 0;
        D1_kr[r] = D1KA(r); D1_kS[r] = D1KE(r);    // kept cards (all, of the group) at r
        D1_rS[r] = D1RE(r);                            // group deck cards available at r (0-2; Erratic 0-7)
        D1_aO[r] = othersCount ? D1RO(r) : 0; }
#undef D1KA
#undef D1KE
#undef D1RA
#undef D1RE
#undef D1RO
    if (RULE != 0 && useRank){                                    // RULE 1 canonical bp/bt (see D1P)
        unsigned pm[16] = {0}, tm[16] = {0}; int any2 = 0, any3 = 0;
        for (int r = 2; r <= 14; r++){
            if (r >= 3){ int q = r - 1, c = chipOf(q), a = D1_kr[q] + D1_rS[q] + D1_aO[q];
                if (a >= 2) any2 = 1;
                if (a >= 3) any3 = 1;
                for (int b = 1; b < 16; b++){
                    if (a >= 2 && b + c >= 14) pm[b] |= 1u << q;
                    if (any3) pm[b] |= 1u;
                    if (any2) tm[b] |= 1u;
                }
            }
            D1P[r][0] = D1T[r][0] = 0;
            for (int b = 1; b < 16; b++){
                D1P[r][b] = (unsigned char)(!pm[b] ? 0 : pm[b-1] == pm[b] ? D1P[r][b-1] : b);
                D1T[r][b] = (unsigned char)(!tm[b] ? 0 : tm[b-1] == tm[b] ? D1T[r][b-1] : b);
            }
        }
    }
    if (RULE != 0 && useStr){                                     // RULE 1 straight / wheel reachability (see D1_sN)
        for (int r = 3; r <= 14; r++){
            for (int j = 1; j <= 5; j++){
                int ok = r - j >= 2, n = 0;
                for (int q = r - 1; ok && q >= r - j; q--){
                    if (D1_kr[q] + D1_rS[q] + D1_aO[q] == 0) ok = 0; else n += D1_kr[q] == 0; }
                D1_sN[r][j] = (unsigned char)(ok ? n : 99);
            }
            int ok = 1, n = 0;
            for (int q = (r - 1 < 5 ? r - 1 : 5); q >= 2; q--){
                if (D1_kr[q] + D1_rS[q] + D1_aO[q] == 0) ok = 0; else n += D1_kr[q] == 0; }
            D1_wN[r] = (unsigned char)(ok ? n : 99);
        }
    }
    int cut = (othersCount && SUFCUT >= 2) ? SUFCUT : 1;      // ranks >= cut+1 forward; rank cut and below: memo
    if (cut > 1){
        if (!smemo) smemo = calloc(SUFCAP, sizeof *smemo);
        if (sctx_n + 16 > (uint32_t)(SCTXCAP * 7 / 10)){          // id table full: restart ids, and the memo with them
            memset(sctx_key, 0, sizeof sctx_key); sctx_n = 0; memset(smemo, 0, SUFCAP * sizeof *smemo); sfill = 0; }
        D1_flags = useRank | useStr << 1 | (sx >= 0) << 2 | RULE << 3;
#ifdef ERRATIC                                                   // 14 bits per rank: kr 4 | kS 3 | rS 3 | aO 4 (<= 112 bits)
        u128 d = 0; for (int r = 2; r <= cut; r++){
            d |= (u128)(D1_kr[r] | D1_kS[r] << 4 | D1_rS[r] << 7 | D1_aO[r] << 10) << (14 * (r - 2)); D1_desc[r] = d;
            const u128 ck = d | ((u128)D1_flags << 112) | ((u128)r << 120);      // nonzero (r >= 2)
#else
        u128 d = 0; for (int r = 2; r <= cut; r++){             // <= 80 bits (cut <= 9)
            d |= (u128)(D1_kr[r] | D1_kS[r] << 3 | D1_rS[r] << 5 | D1_aO[r] << 7) << (10 * (r - 2)); D1_desc[r] = d;
            const u128 ck = d | ((u128)D1_flags << 80) | ((u128)r << 88);        // nonzero (r >= 2)
#endif
            u64 x = (u64)ck * 0x9E3779B97F4A7C15ULL ^ (u64)(ck >> 64) * 0xD6E8FEB86659FD93ULL;
            unsigned i = (unsigned)(x >> 40) & (SCTXCAP - 1);
            while (sctx_key[i] && sctx_key[i] != ck) i = (i + 1) & (SCTXCAP - 1);
            if (!sctx_key[i]){ sctx_key[i] = ck; sctx_id[i] = ++sctx_n; }
            D1_ctx[r] = (u64)sctx_id[i] << H1KB; }      // above the state bits
    }
    HT1 *cur = &H1A, *nxt = &H1B; h1_reset(cur); h1_reset(nxt);
    H1MASK = m <= 5 ? (1 << 13) - 1 : (m <= 7 ? (1 << 16) - 1 : H1CAP - 1);
    h1_add(cur, 0, 1.0);
    const int ru = RULE != 0, ci = useRank * 4 + useStr * 2 + (sx >= 0);   // specialised clone (RULE is 0 or 1 here)
    double win = FWD_TAB[ru][ci](&cur, &nxt, m, cut);
    if (cut > 1){ SufFn suf = SUF_TAB[ru][ci];
        for (int it = 0; it < cur->n; it++)                          // states entering rank `cut`
            win += cur->val[it] * suf(cut, cur->key[it] & ~15u, m - (int)(cur->key[it] & 15)); }
    return win / binom(Ncur, m);
}

// ======================================================================= per-state structure
static int HS, hidx[16];
#ifndef RELCAP
#define RELCAP 65536
#endif                         // Checkered has 47,873 physical edges
static int nrel; static u64 relH[RELCAP], relA[RELCAP]; static unsigned char relAc[RELCAP];
static int relHl[RELCAP];                     // hand part as local mask (bits = positions in hidx)
static double F[1024][6];                    // F[kl][j]: # edges with hand part subset of kl, |deck part| = j
static int U[6][1024];                       // U[m][kl]: union of hand parts subset of kl with |deck part| <= m

// ---- incremental set_state inside one action's enumeration (K fixed, H = K u X, H u R = K u R fixed).
// Base raw table over all edges in K-local coordinates; per draw only edges touching X are corrected.
// F stays exact; U keeps the stale (old) contributions too, i.e. becomes a superset -> junk filter weaker, still exact.
// Aggregated per-card moves: an edge whose deck part contains exactly one drawn card x moves from (K-part, j0) to
// (K-part + x, j0 - 1). cx->D[x] holds these moves summed over all edges containing x: (K-local mask, j0, count).
// Edges with >= 2 drawn cards are then fixed explicitly from the per-pair lists (each at its two lowest drawn cards).
typedef struct { short kl, j, c; } Mv;
// Round 8: one context = everything below; several are kept (CtxS slots) so that a race arm revisited in a later
// halving round or re-scoring reuses its context instead of rebuilding it (64% of builds were repeats at d = 4).
// Buffers are kept between builds and grown as needed; only the touched per-pair counts are reset.
typedef struct {
    u64 K, R, KR; int Kn, Kidx[16]; unsigned long long used;
    double Fb[1024][6]; int Ub[6][1024];
    int *Ekl, *Ej0; u64 *Erest; int *List[64], ListN[64];
    Mv *D[64]; int DN[64]; unsigned char Win1[64];
    int *Pair[64*64], PairN[64*64], PairT[64*64], PairTN;
    int Cap, *ListBuf, ListCap, *PairBuf, PairCap; Mv *DBuf; int DCap;
    u64 *sub; int ns, subCap;
} CtxS;
static int ENUM_ON = 0; static CtxS *cx;
static int DFS_MAX_M = 3;                         // draws <= DFS_MAX_M use P_dfs, larger use P_ie (exact modes set 0)
static int ctxAgg[1024*8];                          // scratch, all zero between uses
#define NCTX 24                                     // cached leaf contexts (slot 0: uncached, CERT and exact paths)
static CtxS *ctxSlot[NCTX + 1]; static unsigned long long ctxTick = 0; static int ctxNoInc = -1;
static CtxS *ctx_slot(int i){ if (!ctxSlot[i]){ ctxSlot[i] = calloc(1, sizeof(CtxS)); ctxSlot[i]->K = ~0ULL; } return ctxSlot[i]; }
static void ctx_build(u64 K, u64 R, u64 *sub, int ns){
    for (int t = 0; t < cx->PairTN; t++) cx->PairN[cx->PairT[t]] = 0; cx->PairTN = 0;   // this slot's previous build
    cx->K = K; cx->KR = K | R; cx->Kn = 0; for (int c = 0; c < 64; c++) if (K >> c & 1) cx->Kidx[cx->Kn++] = c;
    int KS = 1 << cx->Kn;                                            // K <= 10 cards (Painted keeps up to 9)
    memset(cx->Fb, 0, KS * sizeof cx->Fb[0]); for (int m = 0; m < 6; m++) memset(cx->Ub[m], 0, KS * sizeof(int));
    if (ns > cx->Cap){ cx->Cap = ns + ns / 2; free(cx->Ekl); free(cx->Ej0); free(cx->Erest);
        cx->Ekl = malloc(cx->Cap * sizeof(int)); cx->Ej0 = malloc(cx->Cap * sizeof(int)); cx->Erest = malloc(cx->Cap * sizeof(u64)); }
    int cnt[64] = {0}, ninc = 0, npair = 0;
    for (int i = 0; i < ns; i++){ u64 e = sub[i]; int l = 0; for (int t = 0; t < cx->Kn; t++) if (e >> cx->Kidx[t] & 1) l |= 1 << t;
        u64 r = e & ~K; int j = pc(r);
        cx->Ekl[i] = l; cx->Erest[i] = r; cx->Ej0[i] = j;
        cx->Fb[l][j] += 1; for (int m = j; m < 6; m++) cx->Ub[m][l] |= l;
        ninc += j; npair += j * (j - 1) / 2;
        for (; r; r &= r - 1) cnt[__builtin_ctzll(r)]++; }
    if (ninc > cx->ListCap){ cx->ListCap = ninc + ninc / 2; free(cx->ListBuf); cx->ListBuf = malloc(cx->ListCap * sizeof(int)); }
    if (ninc > cx->DCap){ cx->DCap = ninc + ninc / 2; free(cx->DBuf); cx->DBuf = malloc(cx->DCap * sizeof(Mv)); }
    if (npair > cx->PairCap){ cx->PairCap = npair + npair / 2; free(cx->PairBuf); cx->PairBuf = malloc((cx->PairCap > 0 ? cx->PairCap : 1) * sizeof(int)); }
    int off = 0; for (int c = 0; c < 64; c++){ cx->List[c] = cx->ListBuf + off; cx->ListN[c] = 0; off += cnt[c]; }
    for (int i = 0; i < ns; i++){ int key = cx->Ekl[i] << 3 | cx->Ej0[i];        // per card: packed (K-part, j0) of its edges
        for (u64 r = cx->Erest[i]; r; r &= r - 1){ int c = __builtin_ctzll(r); cx->List[c][cx->ListN[c]++] = key; } }
    int dof = 0;
    for (int c = 0; c < 64; c++){ cx->D[c] = cx->DBuf + dof; cx->DN[c] = 0; cx->Win1[c] = 0; if (!cx->ListN[c]) continue;
        int *L = cx->List[c], nd = 0; Mv *D = cx->D[c];
        for (int q = 0; q < cx->ListN[c]; q++){ int key = L[q]; if (!ctxAgg[key]++){ D[nd].kl = (short)(key >> 3); D[nd].j = (short)(key & 7); nd++; } }
        for (int q = 0; q < nd; q++){ int key = D[q].kl << 3 | D[q].j; D[q].c = (short)ctxAgg[key]; ctxAgg[key] = 0; if (D[q].j == 1) cx->Win1[c] = 1; }
        cx->DN[c] = nd; dof += nd; }
    for (int i = 0; i < ns; i++) if (cx->Ej0[i] >= 2) for (u64 a = cx->Erest[i]; a; a &= a - 1){ int x = __builtin_ctzll(a);
        for (u64 b = a & (a - 1); b; b &= b - 1){ int pq = x * 64 + __builtin_ctzll(b); if (!cx->PairN[pq]++) cx->PairT[cx->PairTN++] = pq; } }
    int pof = 0; for (int t = 0; t < cx->PairTN; t++){ int pq = cx->PairT[t]; cx->Pair[pq] = cx->PairBuf + pof; pof += cx->PairN[pq]; cx->PairN[pq] = 0; }
    for (int i = 0; i < ns; i++) if (cx->Ej0[i] >= 2) for (u64 a = cx->Erest[i]; a; a &= a - 1){ int x = __builtin_ctzll(a);
        for (u64 b = a & (a - 1); b; b &= b - 1){ int pq = x * 64 + __builtin_ctzll(b); cx->Pair[pq][cx->PairN[pq]++] = i; } }
    if (ctxNoInc < 0) ctxNoInc = getenv("NOINC") != NULL;
    ENUM_ON = !ctxNoInc;
}
static void enum_ctx_set(u64 K, u64 R, u64 *sub, int ns){ cx = ctx_slot(0); cx->K = ~0ULL; ctx_build(K, R, sub, ns); }
static void enum_ctx_clear(void){ ENUM_ON = 0; }
static int set_state_inc(u64 H){
    u64 X = H & ~cx->K; int posX[64], mapT[1024];
    int kt = 0; for (int j = 0; j < HS; j++){ int c = hidx[j]; if (cx->K >> c & 1) kt++; else posX[c] = j; }
    int posK[16]; kt = 0; for (int j = 0; j < HS; j++) if (cx->K >> hidx[j] & 1) posK[kt++] = j;
    int KS = 1 << cx->Kn; for (int v = 0; v < KS; v++){ int l = 0; for (int t = 0; t < cx->Kn; t++) if (v >> t & 1) l |= 1 << posK[t]; mapT[v] = l; }
    int S = 1 << HS;
    for (int k = 0; k < S; k++){ for (int j = 0; j < 6; j++) F[k][j] = 0; for (int m = 0; m < 6; m++) U[m][k] = 0; }
    for (int v = 0; v < KS; v++){ int l = mapT[v]; for (int j = 0; j < 6; j++) F[l][j] = cx->Fb[v][j]; for (int m = 0; m < 6; m++) U[m][l] = mapT[cx->Ub[m][v]]; }
    for (u64 xs = X; xs; xs &= xs - 1){ int x = __builtin_ctzll(xs); if (cx->Win1[x]) return 1;   // single-card moves
        int bx = 1 << posX[x]; const Mv *d = cx->D[x];
        for (int q = 0; q < cx->DN[x]; q++){ int l = mapT[d[q].kl], j = d[q].j, lx = l | bx;
            F[l][j] -= d[q].c; F[lx][j-1] += d[q].c; for (int m = j - 1; m < 6; m++) U[m][lx] |= lx; } }
    for (u64 xs = X; xs; xs &= xs - 1){ int x = __builtin_ctzll(xs);                            // edges with >= 2 drawn
        for (u64 ys = xs & (xs - 1); ys; ys &= ys - 1){ int y = __builtin_ctzll(ys), pq = x * 64 + y;
            u64 below = X & ((1ULL << y) - 1);
            for (int q = 0; q < cx->PairN[pq]; q++){ int i = cx->Pair[pq][q]; u64 rest = cx->Erest[i];
                if ((rest & below) != (1ULL << x)) continue;    // handled at its two lowest drawn cards
                u64 nx = rest & X; int j0 = cx->Ej0[i], jn = j0 - pc(nx);
                if (jn == 0) return 1;
                int l0 = mapT[cx->Ekl[i]], l = l0;
                for (u64 t = nx; t; t &= t - 1){ int b = 1 << posX[__builtin_ctzll(t)]; l |= b;
                    F[l0 | b][j0 - 1] -= 1; F[l0][j0] += 1; }    // undo the single-card moves
                F[l0][j0] -= 1; F[l][jn] += 1; for (int m = jn; m < 6; m++) U[m][l] |= l; } } }
    for (int b = 0; b < HS; b++) for (int k = 0; k < S; k++) if (k >> b & 1){
        for (int j = 0; j < 6; j++) F[k][j] += F[k ^ (1 << b)][j];
        for (int m = 0; m < 6; m++) U[m][k] |= U[m][k ^ (1 << b)]; }
    nrel = -1;                                                  // rel lists not built (P_dfs unusable here)
    return 0;
}
static int set_state(u64 H, u64 R){          // returns 1 if H already wins
    Rm = R; Ncur = pc(R); HS = 0;
    for (int c = 0; c < 64; c++) if (H >> c & 1) hidx[HS++] = c;
    if (ENUM_ON && DFS_MAX_M == 0 && (H & cx->K) == cx->K && (H | R) == cx->KR) return set_state_inc(H);
    nrel = 0; u64 HR = H | R;
#ifndef __BMI2__
    // byte lookup tables: local hand-bit index of every card byte (replaces the per-edge bit loop)
    static int LT[8][256]; int lb[8] = {0}, act = 0;
    for (int j = 0; j < HS; j++) lb[hidx[j] >> 3] = 1;
    for (int b = 0; b < 8; b++) if (lb[b]){ act |= 1 << b;
        int pos[8], np = 0; for (int j = 0; j < HS; j++) if ((hidx[j] >> 3) == b) pos[np++] = j;
        int bits[8]; for (int t = 0; t < np; t++) bits[t] = hidx[pos[t]] & 7;
        for (int v = 0; v < 256; v++){ int l = 0; for (int t = 0; t < np; t++) if (v >> bits[t] & 1) l |= 1 << pos[t]; LT[b][v] = l; } }
#endif
    for (int i = 0; i < NEL; i++){ u64 e = EL[i]; if (e & ~HR) continue;
        u64 a = e & ~H; if (!a) return 1;
        relH[nrel] = e & H; relA[nrel] = a; relAc[nrel] = pc(a);
#ifdef __BMI2__
        relHl[nrel] = (int)_pext_u64(e, H); nrel++; }          // hand part as local bits, one instruction
#else
        { u64 eh = e & H; int l = 0; while (eh){ int b = __builtin_ctzll(eh) >> 3; l |= LT[b][(eh >> (8 * b)) & 255]; eh &= ~(0xFFULL << (8 * b)); } relHl[nrel] = l; nrel++; } }
    (void)act;
#endif
    int S = 1 << HS;
    for (int k = 0; k < S; k++){ for (int j = 0; j < 6; j++) F[k][j] = 0; for (int m = 0; m < 6; m++) U[m][k] = 0; }
    for (int i = 0; i < nrel; i++) if (relAc[i] <= 5){ F[relHl[i]][relAc[i]] += 1; for (int m = relAc[i]; m < 6; m++) U[m][relHl[i]] |= relHl[i]; }
    for (int b = 0; b < HS; b++) for (int k = 0; k < S; k++) if (k >> b & 1){
        for (int j = 0; j < 6; j++) F[k][j] += F[k ^ (1 << b)][j];
        for (int m = 0; m < 6; m++) U[m][k] |= U[m][k ^ (1 << b)]; }
    return 0;
}

// ---- independent-set counter (cross-check)
static int n_live; static u64 *byTop[64]; static int nTop[64], capTop[64]; static double Icnt[16]; static int Mdfs;
static void dfs(int start, u64 S, int s){
    Icnt[s]++; if (s == Mdfs) return;
    for (int c = start; c < n_live; c++){ u64 S2 = S | (1ULL << c); int ok = 1;
        for (int i = 0; i < nTop[c]; i++) if ((byTop[c][i] & ~S2) == 0){ ok = 0; break; }
        if (ok) dfs(c + 1, S2, s + 1); }
}
static double P_dfs(u64 K, int m){
    u64 L = 0; int map[64];
    static u64 A[RELCAP]; int na = 0;
    for (int i = 0; i < nrel; i++) if (!(relH[i] & ~K) && relAc[i] <= m){ A[na++] = relA[i]; L |= relA[i]; }
    n_live = 0; for (int c = 0; c < 64; c++) if (L >> c & 1) map[c] = n_live++;
    for (int c = 0; c < n_live; c++) nTop[c] = 0;
    for (int i = 0; i < na; i++){ u64 a = A[i], b = 0; int top = 0;
        while (a){ int c = __builtin_ctzll(a); a &= a - 1; b |= 1ULL << map[c]; top = map[c]; }
        if (nTop[top] == capTop[top]){ capTop[top] = capTop[top]*2 + 16; byTop[top] = realloc(byTop[top], capTop[top]*sizeof(u64)); }
        byTop[top][nTop[top]++] = b; }
    memset(Icnt, 0, sizeof Icnt); Mdfs = m; dfs(0, 0, 0);
    double nonwin = 0; int blanks = Ncur - n_live;
    for (int j = 0; j <= m; j++) nonwin += Icnt[j] * binom(blanks, m - j);
    return 1.0 - nonwin / binom(Ncur, m);
}

static double P_ie(u64 K, int m);
static double P_exact(u64 K, int m){ return m <= DFS_MAX_M ? P_dfs(K, m) : P_ie(K, m); }
long long catub_calls = 0, cat_hits = 0, cat_miss = 0;
// Global memo for category probabilities. Each key holds everything the value depends on:
//   suit s : (kept cards of s, deck cards of s, m, #other deck cards)  - suit index itself is irrelevant
//   ranks  : per rank (#kept, #in deck), m
//   straight: per rank (kept?, #in deck), m
#ifndef CCAP
#define CCAP (1 << 21)
#endif
static u128 *ckey; static double *cval; static unsigned char *cused; static int cfill = 0;
static int cache_get(u128 k, double *v){
    u64 x = (u64)k * 0x9E3779B97F4A7C15ULL ^ (u64)(k >> 64) * 0xD6E8FEB86659FD93ULL; unsigned i = (unsigned)(x >> 43) & (CCAP - 1);
    while (cused[i]){ if (ckey[i] == k){ *v = cval[i]; return 1; } i = (i + 1) & (CCAP - 1); }
    return 0;
}
static void cache_put(u128 k, double v){
    if (cfill > CCAP * 0.7){ memset(cused, 0, CCAP); cfill = 0; }
    u64 x = (u64)k * 0x9E3779B97F4A7C15ULL ^ (u64)(k >> 64) * 0xD6E8FEB86659FD93ULL; unsigned i = (unsigned)(x >> 43) & (CCAP - 1);
    while (cused[i]){ if (ckey[i] == k) return; i = (i + 1) & (CCAP - 1); }
    cused[i] = 1; ckey[i] = k; cval[i] = v; cfill++;
}
static int USE_DP1 = 1;
static long long cp_calls[9], cp_miss[9], cp_states[9]; static double cp_time[9]; static int CATPROF = 0;
#ifdef ERRATIC
#include "erratic/kernels.h"
#endif
static double catP(u64 K, int m, int which){          // which 0-3 suit, 4 ranks, 5 straights, 6 ranks|straights
#ifdef ERRATIC
    return catP_err(K, m, which);
#endif
    if (!ckey){ ckey = malloc(CCAP * sizeof(u128)); cval = malloc(CCAP * sizeof(double)); cused = calloc(CCAP, 1); }
    // per-(K, deck) profiles, recomputed only when K or the deck changes (P_ie / catUB call catP repeatedly)
    static u64 lK = ~0ULL, lR = ~0ULL; static u128 profC, profS; static u64 skm[4], srm[4]; static int snr[4];
    static u64 gkm[4], grm[4], goth[4]; static int gnr[4];                 // flush groups (Checkered)
    if ((K != lK || Rm != lR) && NIB){ lK = K; lR = Rm; profC = profS = 0;   // fast path: one nibble per rank
        u64 RK = Rm & ~K;
        for (int s2 = 0; s2 < 4; s2++){ skm[s2] = srm[s2] = 0; }
        for (int r = 2; r <= 14; r++){ if (RSH[r] < 0) continue;
            int kn = (int)(K >> RSH[r]) & 15, rn = (int)(RK >> RSH[r]) & 15, kc = pc(kn), rc = pc(rn);
            for (int s2 = 0; s2 < 4; s2++){ skm[s2] |= (u64)(kn >> s2 & 1) << (r-2); srm[s2] |= (u64)(rn >> s2 & 1) << (r-2); }
            profC |= (u128)(kc | rc << 3) << (6 * (r - 2)); profS |= (u128)((kc > 0) | rc << 3) << (6 * (r - 2)); }
        for (int s2 = 0; s2 < 4; s2++) snr[s2] = pc(srm[s2]);
        if (GROUPS) for (int g = 0; g < NGRP; g++){ gkm[g] = grm[g] = goth[g] = 0; gnr[g] = 0;
            for (int r = 2; r <= 14; r++){ if (RSH[r] < 0) continue;
                int kn = (int)(K >> RSH[r]) & 15, rn = (int)(RK >> RSH[r]) & 15;
                int kg = pc(kn & GM[g]), rg = pc(rn & GM[g]), ko = pc(kn & ~GM[g]), ro = pc(rn & ~GM[g]);
                gkm[g] |= (u64)kg << (2 * (r - 2)); grm[g] |= (u64)rg << (2 * (r - 2)); gnr[g] += rg;
                goth[g] |= (u64)(ko | ro << 2) << (4 * (r - 2)); } } }
    if (K != lK || Rm != lR){ lK = K; lR = Rm; profC = profS = 0;
        for (int s2 = 0; s2 < 4; s2++){ skm[s2] = srm[s2] = 0; snr[s2] = 0; }
        for (int r = 2; r <= 14; r++){ int kc = 0, rc = 0;
            for (int s2 = 0; s2 < 4; s2++){ int t = byRS[r][s2]; if (t < 0) continue;
                if (K >> t & 1){ kc++; skm[s2] |= 1ULL << (r-2); } else if (Rm >> t & 1){ rc++; srm[s2] |= 1ULL << (r-2); snr[s2]++; } }
            profC |= (u128)(kc | rc << 3) << (6 * (r - 2)); profS |= (u128)((kc > 0) | rc << 3) << (6 * (r - 2)); }
        if (GROUPS) for (int g = 0; g < NGRP; g++){ gkm[g] = grm[g] = goth[g] = 0; gnr[g] = 0;   // 2 bits per rank
            for (int r = 2; r <= 14; r++){ int kg = 0, rg = 0, ko = 0, ro = 0;
                for (int s2 = 0; s2 < 4; s2++){ int t = byRS[r][s2]; if (t < 0) continue; int kin = K >> t & 1, rin = !kin && (Rm >> t & 1);
                    if (GM[g] >> s2 & 1){ kg += kin; rg += rin; } else { ko += kin; ro += rin; } }
                gkm[g] |= (u64)kg << (2 * (r - 2)); grm[g] |= (u64)rg << (2 * (r - 2)); gnr[g] += rg;
                goth[g] |= (u64)(ko | ro << 2) << (4 * (r - 2)); } } }
    u128 key = (u128)(which < 4 ? 0 : which) | ((u128)m << 4) | ((u128)RULE << 8);
    if (GROUPS && which >= 8){                    // group masks (2 bits/rank) + other-suit (kept, deck) per rank
        int g = which - 8;
        key = (u128)8 | ((u128)m << 4) | ((u128)RULE << 8) | ((u128)gkm[g] << 9) | ((u128)grm[g] << 35) | ((u128)goth[g] << 61);
    } else if (GROUPS && which < 4){
        key |= ((u128)gkm[which] << 9) | ((u128)grm[which] << 35) | ((u128)(Ncur - gnr[which]) << 61) | ((u128)1 << 68);
    } else if (which >= 8){
        int sx = which - 8;
        // the suit index itself is irrelevant: key on masks only (which -> 8)
        key = (u128)8 | ((u128)m << 4) | ((u128)RULE << 8) | ((u128)skm[sx] << 9) | ((u128)srm[sx] << 22) | (profC << 35);
    } else if (which < 4){
        key |= ((u128)skm[which] << 9) | ((u128)srm[which] << 22) | ((u128)(Ncur - snr[which]) << 35) | ((u128)1 << 42);
    } else {
        key |= (which == 5 ? profS : profC) << 43;   /* 4 and 6 need exact counts */
    }
    double v;
    int wb = which >= 8 ? 8 : which; cp_calls[wb]++;
    if (cache_get(key, &v)){ cat_hits++; return v; }
    cat_miss++; cp_miss[wb]++; long long s0 = dp_states; double t0 = CATPROF ? now() : 0;
    int save = CAT; CAT = which >= 8 ? ((1 << (which - 8)) | 0x30) : which == 6 ? 0x30 : 1 << which; v = USE_DP1 ? P_dp1(K, m) : P_dp(K, m); CAT = save;
    if (CATPROF) cp_time[wb] += now() - t0; cp_states[wb] += dp_states - s0;
    cache_put(key, v); return v;
}
// P(F_a or F_b or U), memoised. Key: the two suits' (kept, deck) rank masks, sorted (suit identity is
// irrelevant), and per rank the kept/deck counts in the two other suits (0-2 each), m, RULE.
long long pair_calls = 0, pair_miss = 0;
static double catP2(u64 K, int m, int a, int b){
#ifdef ERRATIC
    { int sv = CAT; CAT = (1 << a) | (1 << b) | 0x30; double v = P_dp(K, m); CAT = sv; return v; }   // rare: uncached
#endif
    u64 ma = 0, mb = 0; u64 oth = 0;
    for (int r = 2; r <= 14; r++){ int ko = 0, ro = 0;
        for (int s2 = 0; s2 < 4; s2++){ int q = byRS[r][s2]; if (q < 0) continue; int kin = K >> q & 1, rin = !kin && (Rm >> q & 1);
            if (s2 == a){ ma |= (u64)kin << (r-2) | (u64)rin << (r+11); }
            else if (s2 == b){ mb |= (u64)kin << (r-2) | (u64)rin << (r+11); }
            else { ko += kin; ro += rin; } }
        oth |= (u64)(ko | ro << 2) << (4 * (r - 2)); }
    if (ma > mb){ u64 t = ma; ma = mb; mb = t; }
    u128 key = (u128)9 | ((u128)m << 4) | ((u128)RULE << 8) | ((u128)ma << 9) | ((u128)mb << 35) | ((u128)oth << 61);
    double v; pair_calls++;
    if (!ckey){ ckey = malloc(CCAP * sizeof(u128)); cval = malloc(CCAP * sizeof(double)); cused = calloc(CCAP, 1); }
    if (cache_get(key, &v)) return v;
    pair_miss++; int sv = CAT; CAT = (1 << a) | (1 << b) | 0x30; v = P_dp(K, m); CAT = sv;
    cache_put(key, v); return v;
}
// RULE 0, |K| + m == 10, both flushes possible => K lies in suits a,b and all m draws come from them (na + nb == m).
// Then no rank holds 3 cards, so U reduces to the straights 8-Q, 9-K, T-A, and
//   #(F_a and F_b and not U) = sum over rank patterns (ranks 8..A) of the a-side and b-side draws.
// Exact integer count; F_s = 5-card flush with chip sum >= 40 or a straight flush (wheel included).
static unsigned char FOK[8192];                    // FOK[rank mask, bit r-2] for 5-card masks
static void fok_init(void){
    for (int x = 0; x < 8192; x++){ if (__builtin_popcount(x) != 5){ FOK[x] = 0; continue; }
        int sum = 0; for (int r = 2; r <= 14; r++) if (x >> (r-2) & 1) sum += chipOf(r);
        int st = 0; for (int lo = 0; lo + 4 < 13; lo++) if (((x >> lo) & 31) == 31) st = 1;
        if (x == 0x100F) st = 1;                    // A-2-3-4-5
        FOK[x] = sum >= 40 || st; }
}
static double pair_direct(u64 K, int m, int a, int b){
#ifdef ERRATIC
    return -1;                                       // assumes one card per (rank, suit); the generic path is used
#endif
    static int init = 0; if (!init){ fok_init(); init = 1; }
    int ka[2] = {0, 0}, da[2][13], nd[2] = {0, 0}, sidx[2] = {a, b};
    for (int z = 0; z < 2; z++) for (int r = 2; r <= 14; r++){ int q = byRS[r][sidx[z]]; if (q < 0) continue;
        if (K >> q & 1) ka[z] |= 1 << (r-2); else if (Rm >> q & 1) da[z][nd[z]++] = r - 2; }
    int need[2] = {5 - __builtin_popcount(ka[0]), 5 - __builtin_popcount(ka[1])};
    if (need[0] < 0 || need[1] < 0 || need[0] + need[1] != m) return -1;
    int krk = 0; for (int r = 2; r <= 14; r++) for (int s2 = 0; s2 < 4; s2++){ int q = byRS[r][s2]; if (q >= 0 && (K >> q & 1)) krk |= 1 << (r-2); }
    if ((krk & ~(ka[0] | ka[1])) != 0) return -1;
    double cnt[2][128];
    for (int z = 0; z < 2; z++){ memset(cnt[z], 0, sizeof cnt[z]); int n = nd[z], k = need[z];
        if (k > n) return 0;
        int idx[5]; for (int i = 0; i < k; i++) idx[i] = i;
        while (1){ int msk = ka[z]; for (int i = 0; i < k; i++) msk |= 1 << da[z][idx[i]];
            if (FOK[msk]) cnt[z][msk >> 6 & 127] += 1;           // ranks 8..A = bits 6..12
            int i = k - 1; while (i >= 0 && idx[i] == n - k + i) i--; if (i < 0) break;
            idx[i]++; for (int j = i + 1; j < k; j++) idx[j] = idx[j-1] + 1; } }
    static const int W[3] = {0x1F, 0x3E, 0x7C};               // 8-Q, 9-K, T-A within ranks 8..A
    double tot = 0;
    for (int x = 0; x < 128; x++) if (cnt[0][x]) for (int y = 0; y < 128; y++) if (cnt[1][y]){
        int u = x | y; if ((u & W[0]) == W[0] || (u & W[1]) == W[1] || (u & W[2]) == W[2]) continue;
        tot += cnt[0][x] * cnt[1][y]; }
    return tot / binom(Ncur, m);
}
// Exact P via disjoint flushes: P(win) = P(U) + sum_s [ P(F_s or U) - P(U) ],  U = rank hands or straights.
// The F_s are disjoint for final hands <= 9 cards. For 10-14 cards (Painted) two flushes can coexist (never
// three): subtract P(F_a and F_b and not U) = P(F_a or U) + P(F_b or U) - P(U) - P(F_a or F_b or U) for each
// pair of suits that can both reach 5 (~3% of calls; the last term is a 2-suit P_dp). >= 15 cards: P_dp.
long long ie_fallback = 0, ie_pair = 0;
static int SEEIE = 1;                               // env SEEIE=0: always P_dp
// Upper bound P(U) + sum_s [P(F_s or U) - P(U)] (union bound over the events F_s \ U), valid for any hand size and for
// flush groups. *exact (if given) = 1 when P_see(K, m) would return this very number (P_ie path, no pair term).
static double P_ub(u64 K, int m, int *exact){
    int ksA[4], rsA[4], nok = 0;
    for (int s2 = 0; s2 < 4; s2++){ ksA[s2] = pc(K & SMASK[s2]); rsA[s2] = pc(Rm & ~K & SMASK[s2]); }
    double pu = catP(K, m, 6), t = pu;
    for (int s2 = 0; s2 < 4; s2++){
        if (s2 >= NGRP) continue;
        int ks = ksA[s2], rsu = rsA[s2];
        if (ks + (m < rsu ? m : rsu) < 5) continue;
        double pf = catP(K, m, s2); if (pf == 0) continue;
        t += catP(K, m, 8 + s2) - pu; nok++;
    }
    if (exact) *exact = SEEIE && !GROUPS && pc(K) + m < 15 && !(pc(K) + m >= 10 && nok >= 2);
    return t;
}
static double P_ie(u64 K, int m){
    int ksA[4], rsA[4], ok[4]; double pfuA[4];
    for (int s2 = 0; s2 < 4; s2++){ ksA[s2] = pc(K & SMASK[s2]); rsA[s2] = pc(Rm & ~K & SMASK[s2]); }   // s2 = flush group
    if (pc(K) + m >= 15){ ie_fallback++; int sv = CAT; CAT = 0x3f; double v = P_dp(K, m); CAT = sv; return v; }   // three flushes possible
    double pu = catP(K, m, 6), t = pu;              // P(U), cached by rank profile
    for (int s2 = 0; s2 < 4; s2++){
        ok[s2] = 0; if (s2 >= NGRP) continue;
        int ks = ksA[s2], rsu = rsA[s2];
        if (ks + (m < rsu ? m : rsu) < 5) continue;
        double pf = catP(K, m, s2); if (pf == 0) continue;
        double pfu = catP(K, m, 8 + s2);                                        // P(F_s or U), cached
        t += pfu - pu; ok[s2] = 1; pfuA[s2] = pfu;
    }
    if (pc(K) + m >= 10 && !GROUPS)                 // two flushes at once: subtract P(F_a and F_b, not U)
        for (int a = 0; a < 4; a++) if (ok[a]) for (int b = a + 1; b < 4; b++) if (ok[b]){
            int na = ksA[a] >= 5 ? 0 : 5 - ksA[a], nb = ksA[b] >= 5 ? 0 : 5 - ksA[b];
            if (na > rsA[a] || nb > rsA[b] || na + nb > m) continue;
            ie_pair++;
            double d = (RULE == 0 && pc(K) + m == 10) ? pair_direct(K, m, a, b) : -1;   // P(F_a and F_b and not U)
            if (d < 0) d = pfuA[a] + pfuA[b] - pu - catP2(K, m, a, b);
            t -= d;
        }
    return t;
}
// See-ahead bound P(K, m+5): P_ie (cached terms) when it is exact for that hand size and deck, else P_dp.
static double P_see(u64 K, int m){
    if (SEEIE && !GROUPS && pc(K) + m < 15) return P_ie(K, m);
    int sv = CAT; CAT = 0x3f; double v = P_dp(K, m); CAT = sv; return v;
}
// Exact upper bound: P(win) <= sum over categories of P(win in that category).
static double catUB(u64 K, int m, double stop){
    double t = 0; catub_calls++;
    for (int i = 0; i < 6; i++){
        if (i < 4){      // flush group can't reach 5 cards -> 0
            if (i >= NGRP) continue;
            int ks = pc(K & SMASK[i]), rsu = pc(Rm & ~K & SMASK[i]);
            if (ks + (m < rsu ? m : rsu) < 5) continue;
        }
#ifndef ERRATIC                                      // (an Erratic pile can hold 40 cards and straights)
        if (i == 5 && RULE == 0 && NT == 40) continue;   // Abandoned: no straight wins
#endif
        t += catP(K, m, i);
        if (t > stop) break;
    }
    return t;
}

// ======================================================================= V1
typedef struct { u64 K; int m; int lvl; double ub; } Cand;   // lvl (V1 only): 1 = ub is the full catUB
static int cmp_cand(const void *a, const void *b){ double x = ((Cand*)a)->ub, y = ((Cand*)b)->ub; return x < y ? 1 : x > y ? -1 : 0; }
static int cmp_cand_k(const void *a, const void *b){ int r = cmp_cand(a, b); if (r) return r; u64 x = ((Cand*)a)->K, y = ((Cand*)b)->K; return x > y ? 1 : x < y ? -1 : 0; }   // ties: smaller K first

long long v1_calls = 0, v1_evals = 0;
static int TOPK = 0;                              // 0 = exact; k>0 = evaluate only the k best-bounded keeps
static int USE_CATUB = 1;
static int LAZYV1 = 1;                            // env LAZYV1=0: old order (lazy re-keying by full catUB is the default)

static double V1(u64 H, u64 R, u64 *bestK){
    if (set_state(H, R)) return 1.0;
    v1_calls++;
    static Cand cs[1024]; int nc = 0, S = 1 << HS, mink = HS - 5 > 0 ? HS - 5 : 0;
    for (int kl = 0; kl < S - 1; kl++){
        int k = __builtin_popcount(kl); if (k < mink) continue;
        int m = HS - k;
        if (k > mink && (kl & ~U[m][kl])) continue;            // junk-keep dominance (exact)
        double ub = 0; for (int j = 1; j <= m; j++) ub += F[kl][j] * binom(Ncur - j, m - j);
        ub /= binom(Ncur, m); if (ub > 1) ub = 1;
        if (ub <= 0) continue;
        u64 K = 0; for (int j = 0; j < HS; j++) if (kl >> j & 1) K |= 1ULL << hidx[j];
        cs[nc].K = K; cs[nc].m = m; cs[nc].ub = ub; cs[nc].lvl = 0; nc++;
    }
    // max-heap on ub: O(n) build, pop only as many keeps as the loop visits
    for (int i = nc / 2 - 1; i >= 0; i--){ int j = i; Cand x = cs[j];
        while (1){ int c = 2 * j + 1; if (c >= nc) break; if (c + 1 < nc && cs[c+1].ub > cs[c].ub) c++; if (cs[c].ub <= x.ub) break; cs[j] = cs[c]; j = c; }
        cs[j] = x; }
    double best = 0; u64 bk = 0; int hn = nc; Cand popped;
    if (LAZYV1 && !TOPK){
        // Lazy re-keying: a popped keep with only the loose F bound gets its full catUB (a valid, tighter bound) and
        // goes back into the heap; keeps are evaluated exactly in order of the tighter bound. Stops when top <= best.
        while (hn > 0){
            Cand top = cs[0]; if (top.ub <= best) break;
            { Cand x = cs[--hn]; int j = 0;
              while (1){ int c = 2 * j + 1; if (c >= hn) break; if (c + 1 < hn && cs[c+1].ub > cs[c].ub) c++; if (cs[c].ub <= x.ub) break; cs[j] = cs[c]; j = c; }
              if (hn) cs[j] = x; }
            if (USE_CATUB && top.m >= 3 && !top.lvl){
                double c = catUB(top.K, top.m, 2.0); if (c <= best) continue;
                if (c < top.ub) top.ub = c; top.lvl = 1;
                int j = hn++; while (j > 0){ int p = (j - 1) / 2; if (cs[p].ub >= top.ub) break; cs[j] = cs[p]; j = p; } cs[j] = top;
                continue; }
            v1_evals++;
            double p = P_exact(top.K, top.m);
            if (p > best){ best = p; bk = top.K; }
        }
        if (bestK) *bestK = bk;
        return best;
    }
    for (int i = 0; i < nc; i++){
        { Cand top = cs[0]; Cand x = cs[--hn]; int j = 0;               // pop max into slot hn, read it as cs[i] below
          while (1){ int c = 2 * j + 1; if (c >= hn) break; if (c + 1 < hn && cs[c+1].ub > cs[c].ub) c++; if (cs[c].ub <= x.ub) break; cs[j] = cs[c]; j = c; }
          if (hn) cs[j] = x; popped = top; }
        #define CSI popped
        if (CSI.ub <= best) break;
        if (TOPK && i >= TOPK) break;
        if (USE_CATUB && CSI.m >= 3 && catUB(CSI.K, CSI.m, best) <= best) continue;   // exact bound prune
        v1_evals++;
        double p = P_exact(CSI.K, CSI.m);
        if (p > best){ best = p; bk = CSI.K; }
        #undef CSI
    }
    if (bestK) *bestK = bk;
    return best;
}

// ======================================================================= random numbers
static u64 xr_state = 0x9E3779B97F4A7C15ULL;    // xorshift for the test modes' random states
static u64 xr(void){ xr_state ^= xr_state << 13; xr_state ^= xr_state >> 7; xr_state ^= xr_state << 17; return xr_state; }
static u64 mix(u64 x){ x += 0x9E3779B97F4A7C15ULL; x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL; x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL; return x ^ (x >> 31); }

// ======================================================================= racing solver (any d)
// Shortlist keeps by a cheap proxy (p0 = P(K, m + proxy_extra); the top level at d >= 3 uses P(K, m + RACE_PROXY_TOP)),
// then race them with common random numbers: every keep is scored on the same draws. Either successive halving that
// drops a keep once its paired mean difference to the leader is below -z standard errors, or (RACE_SH) Sequential
// Halving on a time budget. Each sample of a keep is the value of the next level's race (V1 at the last discard).
typedef struct { int shortlist, n0, nmax, proxy_extra; double z; int v1topk; } RaceCfg;
static RaceCfg RC[8];
static int COND = 0;                            // conditional sampling (needs proxy_extra == 0)
long long race_v1 = 0;

static double race(u64 H, u64 R, int d, u64 seed, u64 *bestK, int *nused);
static double RACE_BUDGET = 0;                    // env RACE_BUDGET (s): top level stops doubling once the next round won't fit
static int RACE_PROXY_TOP = 5;                    // env RACE_PROXY_TOP=k: top-level shortlist (d >= 3) by P(K, m + k), 0 = p0; computed in parallel
static int RACE_SH = 0;                           // env RACE_SH=1: fixed-budget Sequential Halving at the top level (needs RACE_BUDGET)
static int RESCORE_TOP = 0, RESCORE_IN = 0;     // env RESCORE / RESCORE_IN: fresh draws to re-score the chosen action (top / inner levels);
                                                // RESCORE=-1: re-score with the budget left after racing (RACE_FRAC of it is for racing)
static double RACE_SE = 0, RACE_RAW = 0, RACE_FRAC = 0.7; static int RACE_NRS = 0;
static int RACE_TOPN = 1, RACE_NTOP = 0;          // env RACE_TOPN=n (<= 8, needs RACE_SH): halve down to n keeps and re-score them all
static u64 RACE_TK[8]; static double RACE_TV[8], RACE_TSE[8];   // ... their keeps, values and standard errors, best first
static int LAZYPROXY = 1;                         // env LAZYPROXY=0: compute p0 for every keep
static int LAZYTOP = 1;                           // env LAZYTOP=0: top-level shortlist (d >= 3) computes P(K, m + k) for every keep
static int RACEPROXY_DP = 0;                      // env RACEPROXY_DP=1: old generic P_dp proxy
// Control variates (env RACE_CV=1): each sample of action K on draw X also returns c = P(K u X, CV_M), the chance that the
// whole post-draw hand plus CV_M more cards wins. Its exact mean is P(K, m + CV_M) (one P_see per action), so the value
// v - beta (c - mean) keeps the expectation and loses most of the variance (both are driven by the draw X).
// Used at the top level only (CV_TOPD = its d): at inner levels it changed neither picks nor time (HANDOFF 9, item 30).
static int RACE_CV = 0, CV_M = 0, CV_TOPD = 0; static double LAST_C = 0;
// CV_M <= 2: exact count by one scan of EL (it holds every edge inside K u R): a card completes an edge alone (S1), or
// a pair completes one with both cards outside S1 (recorded once, at its lower card). Same value as P_see, ~50x cheaper.
static double cv_count(u64 Hh, u64 Rr, int mm){
    u64 S1 = 0, pr[64] = {0};
    for (int i = 0; i < NEL; i++){ u64 o = EL[i] & ~Hh; if (o & ~Rr) continue; int k = pc(o);
        if (k == 0) return 1.0; if (k == 1) S1 |= o; else if (k == 2 && mm == 2) pr[__builtin_ctzll(o)] |= o & (o - 1); }
    int N = pc(Rr), n1 = pc(S1); if (mm == 1) return (double)n1 / N;
    double cnt = binom(N, 2) - binom(N - n1, 2);
    for (u64 t = Rr & ~S1; t; t &= t - 1){ int a = __builtin_ctzll(t); cnt += pc(pr[a] & ~S1); }
    return cnt / binom(N, 2);
}
static int cv_m(int d){ return CV_M > 0 ? CV_M : d == 2 ? 2 : 3; }   // env RACE_CVM; default 2 for V1 leaves, 3 above (measured best)
static double cv_control(u64 K, u64 X, u64 R, int d){
    int mm = cv_m(d); if (mm <= 2) return cv_count(K | X, R & ~X, mm);
    u64 sR = Rm; int sN = Ncur; Rm = R & ~X; Ncur = pc(Rm); double c = P_see(K | X, mm); Rm = sR; Ncur = sN;
    return c; }
static double sample_value(u64 K, u64 R, int m, int d, u64 seed, int s);
static int NWORK;                                 // env THREADS: worker processes
// Leaf context for a d = 2 race action K: its samples are V1(K u X, R \ X), so incremental set_state (and P_ie)
// applies exactly as in CERT's bet samples. EL is narrowed to the edges inside K u R while the context is on.
static int RACE_INC = 1;                          // env RACE_INC=0: full set_state + DFS counter at the leaves
static u64 *LC_sub, *LC_saveEL; static int LC_saveNEL, LC_sv, LC_on = 0;
static void enum_ctx_set(u64 K, u64 R, u64 *sub, int ns); static void enum_ctx_clear(void);
static int LEAFCACHE = 1;                         // env LEAFCACHE=0: rebuild every leaf context
static void leaf_on(u64 K, u64 R){
    if (!RACE_INC || LC_on) return;
    CtxS *c = NULL; int hit = 0;
    if (LEAFCACHE){ CtxS *old = NULL;
        for (int i = 1; i <= NCTX; i++){ CtxS *t = ctx_slot(i); if (t->K == K && t->R == R){ c = t; hit = 1; break; }
            if (!old || t->used < old->used) old = t; }
        if (!c) c = old; }
    else c = ctx_slot(1);
    c->used = ++ctxTick; cx = c;
    if (!hit){ c->K = ~0ULL;
        if (c->subCap < NE){ free(c->sub); c->subCap = NE; c->sub = malloc(NE * sizeof(u64)); }
        int ns = 0; for (int i = 0; i < NE; i++) if (!(E[i] & ~(K | R))) c->sub[ns++] = E[i];
        c->ns = ns; ctx_build(K, R, c->sub, ns); c->K = K; c->R = R; }
    else { if (ctxNoInc < 0) ctxNoInc = getenv("NOINC") != NULL; ENUM_ON = !ctxNoInc; }
    LC_sub = c->sub; LC_saveEL = EL; LC_saveNEL = NEL; EL = LC_sub; NEL = c->ns; LC_sv = DFS_MAX_M; DFS_MAX_M = 0;
    LC_on = 1;
}
static void leaf_off(void){
    if (!LC_on) return;
    enum_ctx_clear(); DFS_MAX_M = LC_sv; EL = LC_saveEL; NEL = LC_saveNEL; LC_on = 0;
}
static double *RP_CV = NULL;                       // race_parallel: if set, controls go here (same layout as val)
// Persistent worker pool (env RACE_POOL, default 1): the top level forks its workers once per solve instead of once per
// batch, so each worker keeps its memo tables (catP, suffix memo, DP tables) warm across batches. A batch is a job list
// in shared memory; one byte down each worker's command pipe starts it, one byte back says the worker found the list
// empty. Jobs carry (K, m, seed, s), so the samples (and every result) are the same as with race_parallel's forks.
typedef struct { u64 K, seed; int m, s; } PJob;
static const int SH_BATCH = 2;                    // Sequential Halving batches: ~2 items per worker (2-16: no difference)
static int RACE_POOL = 1, POOL_N = 0, POOL_CAP = 1 << 18, pool_cmd[64], pool_res[64]; static pid_t pool_pid[64];
static PJob *pool_job; static double *pool_out; static long long *pool_ctl;   // ctl: [0] next, [1] n, [2] chunk, [8+w] V1 count of worker w
static void pool_start(u64 R, int d){
    if (POOL_N || NWORK <= 1 || !RACE_POOL) return;
    pool_job = mmap(NULL, POOL_CAP * sizeof(PJob), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    pool_out = mmap(NULL, 2 * POOL_CAP * sizeof(double), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    pool_ctl = mmap(NULL, 128 * sizeof(long long), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    fflush(stdout); fflush(stderr);
    for (int w = 0; w < NWORK; w++){ int c[2], r[2]; if (pipe(c) || pipe(r)){ perror("pipe"); exit(4); }
        pid_t p = fork(); if (p < 0){ perror("fork"); exit(4); }
        if (p == 0){ close(c[1]); close(r[0]); for (int v = 0; v < w; v++){ close(pool_cmd[v]); close(pool_res[v]); }
            u64 cur = 0; int on = 0; char b;
            while (read(c[0], &b, 1) == 1 && b == 'g'){
                long long v0 = race_v1, n = pool_ctl[1], ch = pool_ctl[2];
                while (1){ long long i0 = __atomic_fetch_add(&pool_ctl[0], ch, __ATOMIC_RELAXED); if (i0 >= n) break;
                    for (long long i = i0; i < i0 + ch && i < n; i++){ PJob *j = &pool_job[i];
                        if (d == 2 && (!on || j->K != cur)){ leaf_off(); cur = j->K; on = 1; leaf_on(cur, R); }
                        pool_out[i] = sample_value(j->K, R, j->m, d, j->seed, j->s); pool_out[POOL_CAP + i] = LAST_C; } }
                pool_ctl[8 + w] += race_v1 - v0;
                if (write(r[1], "d", 1) != 1) _exit(1); }
            _exit(0); }
        close(c[0]); close(r[1]); pool_cmd[w] = c[1]; pool_res[w] = r[0]; pool_pid[w] = p; }
    POOL_N = NWORK;
}
static void pool_stop(void){
    if (!POOL_N) return;
    for (int w = 0; w < POOL_N; w++){ if (write(pool_cmd[w], "q", 1) != 1){} close(pool_cmd[w]); }
    for (int w = 0; w < POOL_N; w++){ int st; waitpid(pool_pid[w], &st, 0); close(pool_res[w]); race_v1 += pool_ctl[8 + w];
        if (!WIFEXITED(st) || WEXITSTATUS(st)){ fprintf(stderr, "pool worker failed\n"); exit(4); } }
    munmap(pool_job, POOL_CAP * sizeof(PJob)); munmap(pool_out, 2 * POOL_CAP * sizeof(double)); munmap(pool_ctl, 128 * sizeof(long long));
    POOL_N = 0;
}
static void pool_exec(int k){                       // run pool_job[0..k) on the workers, wait for all
    long long ch = k / (POOL_N * 8); if (ch < 1) ch = 1;
    pool_ctl[0] = 0; pool_ctl[1] = k; pool_ctl[2] = ch; __atomic_thread_fence(__ATOMIC_SEQ_CST);
    for (int w = 0; w < POOL_N; w++) if (write(pool_cmd[w], "g", 1) != 1){ perror("pool"); exit(4); }
    for (int w = 0; w < POOL_N; w++){ char b; if (read(pool_res[w], &b, 1) != 1){ fprintf(stderr, "pool worker died\n"); exit(4); } }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}
static void pool_run(Cand *cs, int *ia, int *is_, int n, u64 seed, double *val, int stride){
    for (int o = 0; o < n; o += POOL_CAP){ int k = n - o < POOL_CAP ? n - o : POOL_CAP;
        for (int i = 0; i < k; i++){ PJob *j = &pool_job[i]; j->K = cs[ia[o + i]].K; j->m = cs[ia[o + i]].m; j->seed = seed; j->s = is_[o + i]; }
        pool_exec(k);
        for (int i = 0; i < k; i++) val[ia[o + i] * stride + is_[o + i]] = pool_out[i];
        if (RP_CV) for (int i = 0; i < k; i++) RP_CV[ia[o + i] * stride + is_[o + i]] = pool_out[POOL_CAP + i]; }
}
// Samples in parallel without the pool: item i = (action ia[i], sample is_[i]); workers take contiguous chunks from a
// shared counter (no E-core stragglers). Every sample has its own seeded stream, so results do not depend on THREADS.
static void race_parallel(Cand *cs, int *ia, int *is_, int n, u64 R, int d, u64 seed, double *val, int stride){
    if (!n) return;
    if (POOL_N){ pool_run(cs, ia, is_, n, seed, val, stride); return; }
    double *sh = mmap(NULL, (2 * n + 66) * sizeof(double), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    long long *cnt = (long long*)(sh + 2 * n); long long *next = cnt + 65; *next = 0;
    int nw = NWORK < n ? NWORK : n; pid_t pids[64]; fflush(stdout); fflush(stderr);
    for (int w = 0; w < nw; w++){ pid_t p = fork(); if (p < 0){ perror("fork"); exit(4); }
        if (p == 0){ long long v0 = race_v1;
            int cur = -1, ch = n / (nw * 8); if (ch < 1) ch = 1;
            while (1){ long long i0 = __atomic_fetch_add(next, ch, __ATOMIC_RELAXED); if (i0 >= n) break;
                for (long long i = i0; i < i0 + ch && i < n; i++){ if (d == 2 && ia[i] != cur){ leaf_off(); cur = ia[i]; leaf_on(cs[cur].K, R); }
                    sh[i] = sample_value(cs[ia[i]].K, R, cs[ia[i]].m, d, seed, is_[i]); sh[n + i] = LAST_C; } }
            leaf_off();
            cnt[w] = race_v1 - v0; _exit(0); }
        pids[w] = p; }
    for (int w = 0; w < nw; w++){ int st; waitpid(pids[w], &st, 0); if (!WIFEXITED(st) || WEXITSTATUS(st)){ fprintf(stderr, "race worker failed\n"); exit(4); } race_v1 += cnt[w]; }
    for (int i = 0; i < n; i++) val[ia[i] * stride + is_[i]] = sh[i];
    if (RP_CV) for (int i = 0; i < n; i++) RP_CV[ia[i] * stride + is_[i]] = sh[n + i];
    munmap(sh, (2 * n + 66) * sizeof(double));
}

static u64 draw_X(u64 K, u64 R, int m, u64 seed, int s, u64 *stp){
    int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
    u64 st = mix(seed + 0x1000 * (u64)s); u64 X;
    while (1){                                   // COND: sample only draws that do not win at once
        X = 0;                                   // (their exact probability p0 is added back by the caller)
        for (int i = 0; i < m; i++){ st = mix(st); int j = i + (int)(st % (u64)(n - i)); int t = cards[i]; cards[i] = cards[j]; cards[j] = t; X |= 1ULL << cards[i]; }
        if (!COND) break;
        int w = 0; u64 HX = K | X; for (int i = 0; i < NE; i++) if ((E[i] & ~HX) == 0){ w = 1; break; }
        if (!w) break;
    }
    *stp = st; return X;
}
static double sample_value(u64 K, u64 R, int m, int d, u64 seed, int s){
    u64 st, X = draw_X(K, R, m, seed, s, &st);
    if (d - 1 == 1){ int save = TOPK; TOPK = RC[1].v1topk; race_v1++; double v = V1(K | X, R & ~X, NULL); TOPK = save;
        if (RACE_CV && d == CV_TOPD) LAST_C = cv_control(K, X, R, d); return v; }
    double v = race(K | X, R & ~X, d - 1, mix(st), NULL, NULL);
    if (RACE_CV && d == CV_TOPD) LAST_C = cv_control(K, X, R, d);
    return v;
}

// Control variates: take the new samples [s0, s1) of the alive actions (val = raw value, cvv = raw control), refit one
// pooled beta (within-action centred), and rewrite val = raw - beta (control - mean) for every stored sample.
static void cv_batch(int A, const int *alive, int s0, int s1, int stride, double *val, double *vr, double *cvv, const double *mu,
                     const Cand *cs, int *cvn, double *beta){
    for (int a = 0; a < A; a++) if (alive[a]){ for (int s = s0; s < s1; s++){ int i = a * stride + s; vr[i] = val[i];
            if (COND) cvv[i] = cs[a].ub + (1 - cs[a].ub) * cvv[i]; } cvn[a] = s1; }
    double sxy = 0, sxx = 0; long long ntot = 0;
    for (int a = 0; a < A; a++){ int n = cvn[a]; if (n < 2) continue; double mv = 0, mc = 0; ntot += n;
        for (int s = 0; s < n; s++){ mv += vr[a * stride + s]; mc += cvv[a * stride + s]; } mv /= n; mc /= n;
        for (int s = 0; s < n; s++){ double x = cvv[a * stride + s] - mc; sxy += x * (vr[a * stride + s] - mv); sxx += x * x; } }
    *beta = sxx > 1e-12 * ntot ? sxy / sxx : 0;   // a (near-)constant control leaves rounding noise in sxx: no fit
    for (int a = 0; a < A; a++) for (int s = 0; s < cvn[a]; s++){ int i = a * stride + s; val[i] = vr[i] - *beta * (cvv[i] - mu[a]); }
}

// Adaptive stop for the top level (env RACE_ADAPT=1, with RACE_SH and RACE_BUDGET): after every batch, compare each
// alive action with the leader on the paired (common-draw) differences. A rival whose mean difference + z SE < 0 is
// clearly worse (dropped while more than `keepn` remain). Stop once every rival is clearly worse or provably within eps
// of the leader (mean difference + z SE < eps): the budget is then only a cap. Re-scoring gets the same share of the
// time actually used as it gets of the budget.
// RACE_ADAPT=2: stop instead once the expected opportunity cost of taking the leader, summed over the rivals (normal
// posterior of each paired difference, flat prior: EOC = se (phi(z) - z (1 - Phi(z))), z = gap / se), is below ADAPT_EOC.
static int RACE_ADAPT = 0, ADAPT_MIN = 16; static double ADAPT_Z = 2.5, ADAPT_EPS = 0.001, ADAPT_EOC = 0.0003;
static int adapt_check(int A, int *alive, int *na, int keepn, const double *val, int stride, int done){
    if (done < ADAPT_MIN || *na < 2) return *na < 2;
    int lead = -1; double bm = -1e9;
    for (int a = 0; a < A; a++) if (alive[a]){ double t = 0; for (int s = 0; s < done; s++) t += val[a * stride + s]; t /= done; if (t > bm){ bm = t; lead = a; } }
    int open_ = 0; double eoc = 0;
    for (int b = 0; b < A; b++) if (alive[b] && b != lead){
        double mu = 0, sq = 0; for (int s = 0; s < done; s++){ double x = val[b * stride + s] - val[lead * stride + s]; mu += x; sq += x * x; }
        mu /= done; double se = sqrt(fmax(sq / done - mu * mu, 1e-12) / (done - 1)), ub = mu + ADAPT_Z * se, z = -mu / se;
        eoc += se * (exp(-0.5 * z * z) / sqrt(2 * M_PI) - z * 0.5 * erfc(z / sqrt(2)));
        if (ub < 0){ if (*na > keepn){ alive[b] = 0; (*na)--; } }
        else if (ub >= ADAPT_EPS) open_ = 1; }
    return RACE_ADAPT == 2 ? eoc < ADAPT_EOC : !open_;
}

static double race_body(u64 H, u64 R, int d, u64 seed, u64 *bestK, int *nused);
static double race(u64 H, u64 R, int d, u64 seed, u64 *bestK, int *nused){
    if (!bestK || d < 2 || NWORK <= 1 || !RACE_POOL || POOL_N) return race_body(H, R, d, seed, bestK, nused);
    CV_TOPD = d;                                                  // before the fork: workers compute the control
    pool_start(R, d); double v = race_body(H, R, d, seed, bestK, nused); pool_stop(); return v;
}
static double race_body(u64 H, u64 R, int d, u64 seed, u64 *bestK, int *nused){
    if (d == 1){ int save = TOPK; TOPK = RC[1].v1topk; double v = V1(H, R, bestK); TOPK = save; return v; }
    for (int i = 0; i < NE; i++) if ((E[i] & ~H) == 0) return 1.0;
    double t_race0 = now();                                       // the budget counts the shortlist too
    RaceCfg c = RC[d];
    int hs = pc(H), hi[16], n = 0; for (int q = 0; q < 64; q++) if (H >> q & 1) hi[n++] = q;
    Cand cs[1024]; int nc = 0;
    u64 saveR = Rm; int saveN = Ncur;
    if (bestK && RACE_PROXY_TOP > 0 && c.proxy_extra == 0){
        // Top level only: rank keeps by P(win within m + k cards) (more discards follow, so the immediate p0 matters
        // less); the shortlisted keeps keep exact p0 in ub for COND.
        Rm = R; Ncur = pc(R);
        for (int kl = 0; kl < (1 << hs) - 1; kl++){ int k = __builtin_popcount(kl); if (k < hs - 5) continue;
            u64 K = 0; for (int j = 0; j < hs; j++) if (kl >> j & 1) K |= 1ULL << hi[j];
            cs[nc].K = K; cs[nc].m = hs - k; nc++; }
        int pk = d >= 3 ? RACE_PROXY_TOP : 0;                    // d = 2: p0 (measured best there, 7.2)
        int A_ = c.shortlist && c.shortlist < nc ? c.shortlist : nc;
        double *pv = mmap(NULL, 2 * nc * sizeof(double), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
        int nw = NWORK < nc ? NWORK : nc; pid_t pids[64]; fflush(stdout); fflush(stderr);
        if (LAZYTOP && !GROUPS){                                 // Checkered (values ~0.99): bounds prune nothing, measured slower
            // Lazy: every keep gets the union upper bound P_ub (no multi-flush term; often exact already), then exact
            // P_see only for keeps whose bound can still enter the top A_, in parallel batches. Same top A_ as the full sort.
            for (int w = 0; w < nw; w++){ pid_t pp = nw > 1 ? fork() : 0;
                if (pp == 0){ for (int i = w; i < nc; i += nw){ int ex; pv[i] = P_ub(cs[i].K, cs[i].m + pk, &ex); pv[nc + i] = ex ? pv[i] : -1; }
                    if (nw > 1) _exit(0); break; }
                pids[w] = pp; }
            if (nw > 1) for (int w = 0; w < nw; w++){ int st; waitpid(pids[w], &st, 0); }
            for (int i = 0; i < nc; i++) cs[i].ub = pv[i];
            int ord[1024]; for (int i = 0; i < nc; i++) ord[i] = i;
            for (int i = 1; i < nc; i++){ int x = ord[i], j = i; while (j > 0 && (cs[ord[j-1]].ub < cs[x].ub || (cs[ord[j-1]].ub == cs[x].ub && cs[ord[j-1]].K > cs[x].K))){ ord[j] = ord[j-1]; j--; } ord[j] = x; }
            Cand top[1024]; int nt = 0, i = 0;                        // top[0..nt): exact values, best first (ties: smaller K)
            while (i < nc){
                if (nt == A_ && cs[ord[i]].ub < top[A_ - 1].ub) break; // bounds are sorted: nothing later can enter
                int bi[64], nb = 0;
                while (i < nc && nb < (nw > 1 ? nw : 1)){ if (nt == A_ && cs[ord[i]].ub < top[A_ - 1].ub) break;
                    int q = ord[i++]; if (pv[nc + q] >= 0){ Cand x = cs[q]; x.ub = pv[nc + q];
                        int j; if (nt < A_) j = nt++; else if (x.ub > top[A_ - 1].ub || (x.ub == top[A_ - 1].ub && x.K < top[A_ - 1].K)) j = A_ - 1; else continue;
                        while (j > 0 && (top[j-1].ub < x.ub || (top[j-1].ub == x.ub && top[j-1].K > x.K))){ top[j] = top[j-1]; j--; } top[j] = x; }
                    else bi[nb++] = q; }
                if (!nb) continue;
                int nwb = nw < nb ? nw : nb;
                for (int w = 0; w < nwb; w++){ pid_t pp = nwb > 1 ? fork() : 0;
                    if (pp == 0){ for (int t = w; t < nb; t += nwb) pv[nc + bi[t]] = P_see(cs[bi[t]].K, cs[bi[t]].m + pk); if (nwb > 1) _exit(0); break; }
                    pids[w] = pp; }
                if (nwb > 1) for (int w = 0; w < nwb; w++){ int st; waitpid(pids[w], &st, 0); }
                for (int t = 0; t < nb; t++){ Cand x = cs[bi[t]]; x.ub = pv[nc + bi[t]];
                    int j; if (nt < A_) j = nt++; else if (x.ub > top[A_ - 1].ub || (x.ub == top[A_ - 1].ub && x.K < top[A_ - 1].K)) j = A_ - 1; else continue;
                    while (j > 0 && (top[j-1].ub < x.ub || (top[j-1].ub == x.ub && top[j-1].K > x.K))){ top[j] = top[j-1]; j--; } top[j] = x; }
            }
            for (int a = 0; a < nt; a++) cs[a] = top[a];
            nc = nt;
        } else {
        for (int w = 0; w < nw; w++){ pid_t pp = nw > 1 ? fork() : 0;
            if (pp == 0){ for (int i = w; i < nc; i += nw) pv[i] = P_see(cs[i].K, cs[i].m + pk); if (nw > 1) _exit(0); break; }
            pids[w] = pp; }
        if (nw > 1) for (int w = 0; w < nw; w++){ int st; waitpid(pids[w], &st, 0); }
        for (int i = 0; i < nc; i++) cs[i].ub = pv[i];
        qsort(cs, nc, sizeof(Cand), cmp_cand_k);
        }
        munmap(pv, 2 * nc * sizeof(double));
        for (int a = 0; a < A_; a++) cs[a].ub = P_see(cs[a].K, cs[a].m);
        nc = A_;
    } else
    if (LAZYPROXY && c.proxy_extra == 0 && c.shortlist > 0){
        // Exact top-`shortlist` keeps by p0 without computing p0 for all of them: every keep gets the union bound from
        // F (one set_state), keeps are popped in bound order and get their exact p0 (P_see) only while that bound can
        // still beat the current shortlist. Same shortlist as the full sort (up to exact ties).
        set_state(H, R);
        Cand all[1024]; int na_ = 0, S = 1 << HS;
        for (int kl = 0; kl < S - 1; kl++){ int k = __builtin_popcount(kl); if (k < hs - 5) continue;
            int m = hs - k; double ub = 0; for (int j = 1; j <= m; j++) ub += F[kl][j] * binom(Ncur - j, m - j);
            ub /= binom(Ncur, m); if (ub > 1) ub = 1;
            u64 K = 0; for (int j = 0; j < HS; j++) if (kl >> j & 1) K |= 1ULL << hidx[j];
            all[na_].K = K; all[na_].m = m; all[na_].ub = ub; all[na_].lvl = 0; na_++; }
        qsort(all, na_, sizeof(Cand), cmp_cand);
        Rm = R; Ncur = pc(R);
        const int A_ = c.shortlist;                                  // cs[0..nc) = best exact p0 so far, descending
        for (int i = 0; i < na_; i++){
            if (nc == A_ && all[i].ub <= cs[A_ - 1].ub) break;          // bounds are sorted: nothing later can enter
            Cand x = all[i]; x.ub = P_see(x.K, x.m);
            int j; if (nc < A_) j = nc++; else if (x.ub > cs[A_ - 1].ub) j = A_ - 1; else continue;
            while (j > 0 && cs[j-1].ub < x.ub){ cs[j] = cs[j-1]; j--; } cs[j] = x; }
    } else {
    Rm = R; Ncur = pc(R);
    for (int kl = 0; kl < (1 << hs) - 1; kl++){
        int k = __builtin_popcount(kl); if (k < hs - 5) continue;
        u64 K = 0; for (int j = 0; j < hs; j++) if (kl >> j & 1) K |= 1ULL << hi[j];
        int m = hs - k; cs[nc].K = K; cs[nc].m = m;
        cs[nc].ub = RACEPROXY_DP ? P_dp(K, m + c.proxy_extra) : P_see(K, m + c.proxy_extra); nc++;   // proxy: P(win right after this draw [+extra]), cached P_ie when exact
    }
    qsort(cs, nc, sizeof(Cand), cmp_cand);
    }
    Rm = saveR; Ncur = saveN;
    int A = c.shortlist && c.shortlist < nc ? c.shortlist : nc;
    if (A == 1){ if (bestK) *bestK = cs[0].K; double t = 0; if (d == 2) leaf_on(cs[0].K, R); for (int s = 0; s < c.n0; s++) t += sample_value(cs[0].K, R, cs[0].m, d, seed, s); leaf_off();
        t /= c.n0; return COND ? cs[0].ub + (1 - cs[0].ub) * t : t; }
    double *val = calloc((size_t)A * c.nmax, sizeof(double)); int alive[1024], na = A, done = 0, nn = c.n0;
    double *vr = NULL, *cvv = NULL, cvmu[1024], cvb = 0; int cvn[1024];          // control variates (RACE_CV)
    const int cvon = RACE_CV && bestK; if (bestK) CV_TOPD = d;
    if (cvon){ vr = calloc((size_t)A * c.nmax, sizeof(double)); cvv = calloc((size_t)A * c.nmax, sizeof(double));
        u64 sR = Rm; int sN = Ncur; Rm = R; Ncur = pc(R);
        for (int a = 0; a < A; a++){ cvmu[a] = P_see(cs[a].K, cs[a].m + cv_m(d)); cvn[a] = 0; }
        Rm = sR; Ncur = sN; }
    for (int a = 0; a < A; a++) alive[a] = 1;
    int lead = 0, topn = 1, topi[8] = {0};
    double t_start = t_race0, t_end = RACE_BUDGET; int adapt_stop = 0;
    if (bestK && RACE_SH && RACE_BUDGET > 0){
        // Fixed-budget Sequential Halving (Karnin, Koren & Somekh 2013): ceil(log2 A) rounds with equal time; every
        // survivor gets the same sample indices (common random numbers), the better half by mean goes on.
        int rounds = 0; while ((1 << rounds) < A) rounds++; if (!rounds) rounds = 1;
        double tr = RACE_FRAC * RACE_BUDGET / rounds; static int ia[1 << 20], is_[1 << 20];
        double last_dt = 0; int last_items = 0, P = NWORK > 1 ? NWORK : 1;
        if (RACE_TOPN > 1) topn = RACE_TOPN < A ? RACE_TOPN : A;
        for (int r = 0; r < rounds && na > topn; r++){
            double t0 = now();
            if (r > 0 && last_items){                             // would one more batch overrun the racing share? stop
                int nb_ = (SH_BATCH * P) / na; if (nb_ < 1) nb_ = 1;
                double est = last_dt * (double)((na * nb_ + P - 1) / P) / (double)((last_items + P - 1) / P);
                if (now() - t_start + est > RACE_FRAC * RACE_BUDGET) break; }
            while (done < c.nmax){
                int nb = (NWORK > 1 ? SH_BATCH * NWORK : 8) / na; if (nb < 1) nb = 1; if (done + nb > c.nmax) nb = c.nmax - done;
                double tb = now(); int nitems = 0;
                for (int a = 0; a < A; a++) if (alive[a]) for (int s = done; s < done + nb; s++){ ia[nitems] = a; is_[nitems] = s; nitems++; }
                if (NWORK > 1){ RP_CV = cvv; race_parallel(cs, ia, is_, nitems, R, d, seed, val, c.nmax); RP_CV = NULL; }
                else { int cur = -1; for (int i = 0; i < nitems; i++){ if (d == 2 && ia[i] != cur){ leaf_off(); cur = ia[i]; leaf_on(cs[cur].K, R); }
                    val[ia[i] * c.nmax + is_[i]] = sample_value(cs[ia[i]].K, R, cs[ia[i]].m, d, seed, is_[i]);
                    if (cvv) cvv[ia[i] * c.nmax + is_[i]] = LAST_C; } leaf_off(); }
                if (COND) for (int i = 0; i < nitems; i++){ double *x = &val[ia[i] * c.nmax + is_[i]]; *x = cs[ia[i]].ub + (1 - cs[ia[i]].ub) * *x; }
                if (cvon) cv_batch(A, alive, done, done + nb, c.nmax, val, vr, cvv, cvmu, cs, cvn, &cvb);
                done += nb; double dt = now() - tb; last_dt = dt; last_items = nitems;
                if (RACE_ADAPT && adapt_check(A, alive, &na, topn, val, c.nmax, done)){ adapt_stop = 1; break; }
                if (now() - t0 + dt > tr) break; }                       // at least one batch per round
            if (adapt_stop){ t_end = (now() - t_start) / RACE_FRAC; if (t_end > RACE_BUDGET) t_end = RACE_BUDGET; break; }
            double mean[1024]; int ord[1024], no = 0;
            for (int a = 0; a < A; a++) if (alive[a]){ double t = 0; for (int q = 0; q < done; q++) t += val[a*c.nmax+q]; mean[a] = t / done; ord[no++] = a; }
            for (int i = 1; i < no; i++){ int x = ord[i], j = i; while (j > 0 && mean[ord[j-1]] < mean[x]){ ord[j] = ord[j-1]; j--; } ord[j] = x; }
            int keep = (no + 1) / 2; if (keep < topn || r == rounds - 1) keep = topn; if (keep > no) keep = no;
            for (int i = keep; i < no; i++){ alive[ord[i]] = 0; na--; }
            lead = ord[0];
        }
        if (na > 1){ double bm = -1; for (int a = 0; a < A; a++) if (alive[a]){   // stopped early: leader by mean
            double t = 0; for (int q = 0; q < done; q++) t += val[a*c.nmax+q]; t /= done; if (t > bm){ bm = t; lead = a; } } }
        if (topn > 1){                                            // the best topn survivors by mean, leader first
            double mean[1024]; int ord[1024], no = 0;
            for (int a = 0; a < A; a++) if (alive[a]){ double t = 0; for (int q = 0; q < done; q++) t += val[a*c.nmax+q]; mean[a] = t / done; ord[no++] = a; }
            for (int i = 1; i < no; i++){ int x = ord[i], j = i; while (j > 0 && mean[ord[j-1]] < mean[x]){ ord[j] = ord[j-1]; j--; } ord[j] = x; }
            if (no > topn) no = topn;
            for (int i = 0; i < no; i++) topi[i] = ord[i];
            topn = no; lead = topi[0]; }
    } else
    while (1){
        double t_round = now(); int nitems = 0;
        if (bestK && NWORK > 1){                                   // top level: samples in parallel (fork pool)
            static int ia[1 << 20], is_[1 << 20];
            for (int a = 0; a < A; a++) if (alive[a]) for (int s = done; s < nn; s++){ ia[nitems] = a; is_[nitems] = s; nitems++; }
            RP_CV = cvv; race_parallel(cs, ia, is_, nitems, R, d, seed, val, c.nmax); RP_CV = NULL;
        } else
        for (int a = 0; a < A; a++) if (alive[a]){ if (d == 2) leaf_on(cs[a].K, R);
            for (int s = done; s < nn; s++){
            double v = sample_value(cs[a].K, R, cs[a].m, d, seed, s); nitems++;
            val[a * c.nmax + s] = v; if (cvv) cvv[a * c.nmax + s] = LAST_C; }
            leaf_off(); }
        if (COND) for (int a = 0; a < A; a++) if (alive[a]) for (int s = done; s < nn; s++)
            val[a * c.nmax + s] = cs[a].ub + (1 - cs[a].ub) * val[a * c.nmax + s];   // unbiased: E = p0 + (1-p0) E[V | no win]
        if (cvon) cv_batch(A, alive, done, nn, c.nmax, val, vr, cvv, cvmu, cs, cvn, &cvb);
        done = nn;
        double per_item = nitems ? (now() - t_round) / nitems : 0;
        double bm = -1; for (int a = 0; a < A; a++) if (alive[a]){ double t = 0; for (int s = 0; s < done; s++) t += val[a*c.nmax+s]; t /= done; if (t > bm){ bm = t; lead = a; } }
        for (int a = 0; a < A; a++) if (alive[a] && a != lead){
            double mu = 0, sq = 0; for (int s = 0; s < done; s++){ double x = val[a*c.nmax+s] - val[lead*c.nmax+s]; mu += x; sq += x*x; }
            mu /= done; double var = sq / done - mu * mu; if (var < 1e-12) var = 1e-12;
            if (mu + c.z * sqrt(var / done) < 0){ alive[a] = 0; na--; }
        }
        if (na == 1 || done >= c.nmax) break;
        int nn2 = done * 2 > c.nmax ? c.nmax : done * 2;
        if (bestK && RACE_BUDGET > 0 && now() - t_start + per_item * na * (nn2 - done) > RACE_FRAC * RACE_BUDGET) break;   // time budget (top level)
        nn = nn2;
    }
    if (getenv("RACE_DUMP") && bestK) for (int a = 0; a < A; a++){       // top level only
        double t = 0; for (int s = 0; s < done; s++) t += val[a*c.nmax+s];
        printf("#cand %" PRIu64 " %" PRIu64 " %d %.6f %d\n", H, cs[a].K, cs[a].m, t / done, alive[a]); }
    double t = 0; for (int s = 0; s < done; s++) t += val[lead*c.nmax+s];
    free(val); free(vr); free(cvv);
    if (bestK) *bestK = cs[lead].K; if (nused) *nused = done;
    int rs = bestK ? RESCORE_TOP : RESCORE_IN;
    if (bestK) RACE_RAW = t / done;
    if (rs != 0){
        // Re-score the chosen action on fresh draws (independent of the selection): removes the winner's-curse bias of
        // the in-sample mean. With RESCORE_IN at the inner levels too, the value is an unbiased estimate of the value of
        // the policy actually played, hence (in expectation) a lower bound on the optimum.
        u64 seed2 = mix(seed ^ 0x5eed5eedULL); double *rv, *rcv = NULL;
        if (rs < 0 && topn > 1){
            // Top-n mode: the re-scoring budget is shared by the n keeps, on the same fresh draws; each gets an
            // unbiased value and standard error, and they are ranked by those.
            Cand tc[8]; for (int j = 0; j < topn; j++) tc[j] = cs[topi[j]];
            int cap = 1 << 14, b = (NWORK > 1 ? NWORK : 1) * (RACE_BUDGET > 0 && d >= 4 ? 1 : 4), n = 0;
            double *tv = malloc((size_t)topn * cap * sizeof(double)), *tcv = cvon ? malloc((size_t)topn * cap * sizeof(double)) : NULL;
            int *ia = malloc((size_t)topn * b * sizeof(int)), *is_ = malloc((size_t)topn * b * sizeof(int));
            while (n + b <= cap){ double tb = now(); int ni = 0;
                for (int j = 0; j < topn; j++) for (int i = 0; i < b; i++){ ia[ni] = j; is_[ni] = n + i; ni++; }
                if (NWORK > 1){ RP_CV = tcv; race_parallel(tc, ia, is_, ni, R, d, seed2, tv, cap); RP_CV = NULL; }
                else for (int j = 0; j < topn; j++){ if (d == 2) leaf_on(tc[j].K, R);
                    for (int i = 0; i < b; i++){ tv[j * cap + n + i] = sample_value(tc[j].K, R, tc[j].m, d, seed2, n + i); if (tcv) tcv[j * cap + n + i] = LAST_C; } leaf_off(); }
                n += b; double dt = now() - tb;
                if (n >= (RACE_BUDGET > 0 ? b : 2 * b) && (RACE_BUDGET <= 0 || now() - t_start + dt > t_end)) break; }
            double mu[8], se[8]; int ord[8];
            for (int j = 0; j < topn; j++){ double m = 0, sq = 0;
                for (int i = 0; i < n; i++){ double v = COND ? tc[j].ub + (1 - tc[j].ub) * tv[j * cap + i] : tv[j * cap + i];
                    if (tcv){ double cc = COND ? tc[j].ub + (1 - tc[j].ub) * tcv[j * cap + i] : tcv[j * cap + i]; v -= cvb * (cc - cvmu[topi[j]]); }   // beta from the race: unbiased
                    m += v; sq += v * v; }
                m /= n; mu[j] = m; se[j] = n > 1 ? sqrt(fmax(sq / n - m * m, 0) / (n - 1)) : 0; ord[j] = j; }
            for (int i = 1; i < topn; i++){ int x = ord[i], j = i; while (j > 0 && mu[ord[j-1]] < mu[x]){ ord[j] = ord[j-1]; j--; } ord[j] = x; }
            for (int i = 0; i < topn; i++){ RACE_TK[i] = tc[ord[i]].K; RACE_TV[i] = mu[ord[i]]; RACE_TSE[i] = se[ord[i]]; }
            RACE_NTOP = topn; RACE_NRS = n; RACE_SE = se[ord[0]]; *bestK = tc[ord[0]].K;
            free(tv); free(tcv); free(ia); free(is_);
            return mu[ord[0]];
        }
        if (rs < 0){                                           // top level, budget mode: batches until the budget is used
            int cap = 1 << 16, b = (NWORK > 1 ? NWORK : 1) * (RACE_BUDGET > 0 && d >= 4 ? 1 : 4), n = 0; rv = malloc(cap * sizeof(double)); if (cvon) rcv = malloc(cap * sizeof(double));
            int *ia = calloc(cap, sizeof(int)), *is_ = malloc(cap * sizeof(int));
            while (n + b <= cap){ double tb = now();
                for (int i = 0; i < b; i++) is_[n + i] = n + i;
                if (NWORK > 1){ RP_CV = rcv; race_parallel(cs + lead, ia + n, is_ + n, b, R, d, seed2, rv, 1); RP_CV = NULL; }
                else { if (d == 2) leaf_on(cs[lead].K, R); for (int i = 0; i < b; i++){ rv[n + i] = sample_value(cs[lead].K, R, cs[lead].m, d, seed2, n + i); if (rcv) rcv[n + i] = LAST_C; } leaf_off(); }
                n += b; double dt = now() - tb;
                if (n >= (RACE_BUDGET > 0 ? b : 2 * b) && (RACE_BUDGET <= 0 || now() - t_start + dt > t_end)) break; }
            free(ia); free(is_); rs = n;
        } else { rv = malloc(rs * sizeof(double)); if (cvon) rcv = malloc(rs * sizeof(double));
        if (bestK && NWORK > 1){ int *ia = calloc(rs, sizeof(int)), *is_ = malloc(rs * sizeof(int));
            for (int i = 0; i < rs; i++) is_[i] = i;
            RP_CV = rcv; race_parallel(cs + lead, ia, is_, rs, R, d, seed2, rv, 1); RP_CV = NULL; free(ia); free(is_); }
        else { if (d == 2) leaf_on(cs[lead].K, R); for (int i = 0; i < rs; i++){ rv[i] = sample_value(cs[lead].K, R, cs[lead].m, d, seed2, i); if (rcv) rcv[i] = LAST_C; } leaf_off(); } }
        if (bestK) RACE_NRS = rs;
        double mu = 0, sq = 0;
        for (int i = 0; i < rs; i++){ double v = COND ? cs[lead].ub + (1 - cs[lead].ub) * rv[i] : rv[i];
            if (rcv){ double cc = COND ? cs[lead].ub + (1 - cs[lead].ub) * rcv[i] : rcv[i]; v -= cvb * (cc - cvmu[lead]); }   // beta from the race: unbiased
            mu += v; sq += v * v; }
        mu /= rs; if (bestK) RACE_SE = rs > 1 ? sqrt(fmax(sq / rs - mu * mu, 0) / (rs - 1)) : 0;
        free(rv); free(rcv); return mu;
    }
    return t / done;
}



// ======================================================================= exact d=2 solve
// Draw orbits: draws X related by an automorphism fixing the hand H and the keep K give equal
// values, so each orbit is evaluated once (canonical = smallest mask) and weighted by its size.
static int NG = 0; static int (*G)[64]; static u64 (*Gtab)[8][256];
static void load_group(const char *probpath){
    char p[512]; strcpy(p, probpath); char *dot = strrchr(p, '.'); strcpy(dot, ".grp");
    FILE *f = fopen(p, "r"); if (!f){ NG = 1; G = calloc(1, sizeof *G); for (int i = 0; i < 64; i++) G[0][i] = i; }
    else { int n; if (fscanf(f, "%d %d", &NG, &n) != 2) exit(1); G = calloc(NG, sizeof *G);
        for (int g = 0; g < NG; g++) for (int i = 0; i < n; i++) if (fscanf(f, "%d", &G[g][i]) != 1) exit(1); fclose(f); }
    Gtab = calloc(NG, sizeof *Gtab);
    for (int g = 0; g < NG; g++) for (int b = 0; b < 8; b++) for (int v = 0; v < 256; v++){
        u64 img = 0; for (int j = 0; j < 8; j++) if (v >> j & 1){ int c = 8*b + j; if (c < NT) img |= 1ULL << G[g][c]; }
        Gtab[g][b][v] = img; }
}
static inline u64 gimg(int g, u64 x){ u64 r = 0; for (int b = 0; b < 7; b++) r |= Gtab[g][b][(x >> (8*b)) & 255]; return r; }

// Checkered: swapping the two copies of one (rank, suit) is a symmetry whenever both lie in P (2^26 of them,
// so they are not in the .grp). Canonical choice: if exactly one of the two copies is in X, it is the first
// copy (low slot). Returns the canonical X; *k = number of such types (the copy orbit has 2^k elements).
static const u64 LOWM = 0x3333333333333ULL;      // first copies (suit slots 0,1) of the 13 ranks
static inline u64 copy_canon(u64 X, u64 P, int *k){
    u64 one = P & (P >> 2) & LOWM & (X ^ (X >> 2)); if (k) *k = pc(one);
    return (X & ~(one | one << 2)) | one;
}
long long ex_v1 = 0, ex_orbits = 0;
// exact E_X V1(K u X, R \ X); stab = automorphisms fixing H and K
static int NWORK = 1;                           // worker processes (env THREADS): exact_chance, CERT, race top level
static double exact_chance_part(u64 H, u64 K, u64 R, int m, int *stab, int ns, int wk, int nw, double out[5]);
static double exact_chance(u64 H, u64 K, u64 R, int m, int *stab, int ns, double *nwin){
    double acc[5] = {0,0,0,0,0};                // tot, wsum, wins, orbits, v1 calls
    if (NWORK <= 1){ exact_chance_part(H, K, R, m, stab, ns, 0, 1, acc); }
    else {
        int fds[64][2]; pid_t pids[64];
        fflush(stdout); fflush(stderr);
        for (int w = 0; w < NWORK; w++){
            if (pipe(fds[w])) { perror("pipe"); exit(4); }
            pid_t p = fork(); if (p < 0){ perror("fork"); exit(4); }
            if (p == 0){ close(fds[w][0]); double o[5] = {0,0,0,0,0};
                exact_chance_part(H, K, R, m, stab, ns, w, NWORK, o);
                if (write(fds[w][1], o, sizeof o) != sizeof o) _exit(5); _exit(0); }
            pids[w] = p; close(fds[w][1]);
        }
        for (int w = 0; w < NWORK; w++){ double o[5]; ssize_t got = 0;
            while (got < (ssize_t)sizeof o){ ssize_t r = read(fds[w][0], (char*)o + got, sizeof o - got); if (r <= 0){ fprintf(stderr, "worker %d failed\n", w); exit(4); } got += r; }
            close(fds[w][0]); int st; waitpid(pids[w], &st, 0);
            for (int j = 0; j < 5; j++) acc[j] += o[j]; }
    }
    ex_orbits += (long long)acc[3]; ex_v1 += (long long)acc[4];
    if (fabs(acc[1] - binom(pc(R), m)) > 0.5){ fprintf(stderr, "orbit weights %f != %f\n", acc[1], binom(pc(R), m)); exit(3); }
    if (nwin) *nwin = acc[2] / acc[1];
    return acc[0] / acc[1];
}
// worker wk of nw: draws in blocks of 256 (lexicographic), block b handled iff b % nw == wk
static double exact_chance_part(u64 H, u64 K, u64 R, int m, int *stab, int ns, int wk, int nw, double out[5]){
    (void)H; long long orb0 = ex_orbits, v10 = ex_v1;
    int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
    int idx[8]; for (int i = 0; i < m; i++) idx[i] = i;
    // every successor state lives inside K u R: scan only edges within it
    u64 *sub = malloc(NE * sizeof(u64)); int ns2 = 0; for (int i = 0; i < NE; i++) if (!(E[i] & ~(K | R))) sub[ns2++] = E[i];
    u64 *saveEL = EL; int saveNEL = NEL; EL = sub; NEL = ns2;
    enum_ctx_set(K, R, sub, ns2);
    double tot = 0, wsum = 0, wins = 0; long long it = 0; double t0 = now(), total = binom(n, m);
    const int progress = getenv("PROGRESS") && wk == 0;
    if (progress) fprintf(stderr, "   enumerating %.0f draws, |Stab| = %d\n", total, ns);
    while (1){
        long long blk = it++ >> 8;
        if (progress && it % 200000 == 0) fprintf(stderr, "     %lld/%.0f draws, %.0fs, orbits %lld\n", it, total, now() - t0, ex_orbits);
        if (blk % nw != wk) goto next;
        u64 X = 0; for (int i = 0; i < m; i++) X |= 1ULL << cards[idx[i]];
        int canon = 1, fix = 0, ck = 0;
        if (GROUPS && copy_canon(X, R, &ck) != X) goto next;   // Checkered: copy-canonical draws only
        for (int q = 0; q < ns; q++){ u64 y = gimg(stab[q], X); if (GROUPS) y = copy_canon(y, R, NULL);
            if (y < X){ canon = 0; break; } if (y == X) fix++; }
        if (canon){
            double w = (double)ns / fix * (double)(1ULL << ck);   // orbit size = |Stab| / |Stab_X| (x 2^ck copy choices)
            ex_orbits++;
            double v = V1(K | X, R & ~X, NULL); if (v >= 1) wins += w; else ex_v1++;
            tot += w * v; wsum += w;
        }
        next:;
        int i = m - 1; while (i >= 0 && idx[i] == n - m + i) i--; if (i < 0) break;
        idx[i]++; for (int j = i + 1; j < m; j++) idx[j] = idx[j-1] + 1;
    }
    enum_ctx_clear();
    EL = saveEL; NEL = saveNEL; free(sub);
    out[0] = tot; out[1] = wsum; out[2] = wins; out[3] = ex_orbits - orb0; out[4] = ex_v1 - v10;
    ex_orbits = orb0; ex_v1 = v10;              // the caller adds the totals
    return 0;
}

// ======================================================================= CERT (env CERT=delta)
// Exact 2-discard solve with delta-certified pruning of actions. The first action (best p0) and every
// survivor are solved exhaustively, so the reported value is exact; optimality fails with probability
// <= (#cert-pruned actions) * delta. Per screening pass, parallel over actions (fork pool, shared
// counter): catUB(m+5) -> see-ahead P_dp(m+5) -> betting test on <= BET_MAXN samples on one core;
// undecided actions continue the bet in parallel batches (bet_deep).
static double CERT_DELTA = 0; static int cert_pruned = 0; static long long cert_samples = 0;
typedef struct { int status; double ub, est, s, s2, logcap; long long n; } ActRes;   // status: 1 catUB, 2 see-ahead, 3 cert-pruned, 0 survivor
static void cert_bet(u64 K, u64 R, int m, double p0, double best, ActRes *r);
static void act_screen(u64 K, u64 R, int m, double p0, double best, ActRes *r){
    Rm = R; Ncur = pc(R); r->ub = 1; r->est = p0;
    if (catUB(K, m + 5, best) <= best){ r->status = 1; return; }
    Rm = R; Ncur = pc(R);
    double ub = P_see(K, m + 5); r->ub = ub;
    if (ub <= best){ r->status = 2; return; }
    cert_bet(K, R, m, p0, best, r);
}
// Betting test (Waudby-Smith & Ramdas): H0: E[V1 | no immediate win] >= thr. Capital prod(1 + lam_i (thr - x_i)),
// lam_i predictable in [0, 0.5/(1-thr)]: nonnegative supermartingale under H0, so by Ville stopping at
// capital >= 1/delta errs with prob <= delta at any stopping time. Sample i uses its own seeded stream
// (shared with bet_values), so results do not depend on THREADS.
static long long BET_MAXN = 1024;
static int BETDFS = 0;                          // env BETDFS: DFS_MAX_M for bet samples (0 = incremental set_state + P_ie)
static void cert_bet(u64 K, u64 R, int m, double p0, double best, ActRes *r){
    r->s = r->s2 = 0; r->n = 0; r->status = 0; r->ub = 1; r->est = p0;
    double thr = (best - p0) / (1 - p0);
    if (thr >= 1){ r->status = 0; return; }
    if (thr <= 0){ r->status = 0; return; }                  // cannot be beaten by sampling alone
    int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
    u64 *sub = malloc(NE * sizeof(u64)); int ns2 = 0; for (int i = 0; i < NE; i++) if (!(E[i] & ~(K | R))) sub[ns2++] = E[i];
    u64 *saveEL = EL; int saveNEL = NEL; EL = sub; NEL = ns2;
    int sv = DFS_MAX_M; DFS_MAX_M = BETDFS; if (!BETDFS) enum_ctx_set(K, R, sub, ns2);
    double logcap = 0, target = log(1 / CERT_DELTA), cap = 0.5 / (1 - thr);
    double pm = thr, pv = 0.25, pw = 1;                          // prior pseudo-observation for lambda only
    u64 seed = 0xC0FFEEULL ^ K;
    for (long long i = 0; i < BET_MAXN; i++){
        double mu_hat = (r->s + pw * pm) / (i + pw), var_hat = (r->s2 + pw * (pv + pm * pm)) / (i + pw) - mu_hat * mu_hat;
        if (var_hat < 1e-4) var_hat = 1e-4;
        double g = thr - mu_hat, lam = g > 0 ? g / (var_hat + g * g) : 0; if (lam > cap) lam = cap;
        u64 st = mix(seed ^ (0x51ED27ULL * (u64)(i + 1))), X;
        while (1){ int p[64]; memcpy(p, cards, n * sizeof(int)); X = 0;
            for (int j = 0; j < m; j++){ st = mix(st); int rr = j + (int)(st % (u64)(n - j)); int t = p[j]; p[j] = p[rr]; p[rr] = t; X |= 1ULL << p[j]; }
            u64 KX = K | X; int win = 0; for (int e = 0; e < ns2; e++) if (!(sub[e] & ~KX)){ win = 1; break; }
            if (!win) break; }
        double x = V1(K | X, R & ~X, NULL);
        logcap += log1p(lam * (thr - x));
        r->s += x; r->s2 += x * x; r->n = i + 1; cert_samples++;
        if (logcap >= target){ r->status = 3; break; }
        if (r->n >= 256 && p0 + (1 - p0) * r->s / r->n > best - 0.002) break;   // near-tie: solve exhaustively
    }
    r->est = p0 + (1 - p0) * r->s / (r->n ? r->n : 1); r->ub = logcap; r->logcap = logcap;   // ub field holds log-capital in bet mode
    if (!BETDFS) enum_ctx_clear(); DFS_MAX_M = sv; EL = saveEL; NEL = saveNEL; free(sub);
}
// values x_i (conditional draws, same stream as cert_bet) for i in [i0, i1), computed by all workers
static void bet_values(u64 K, u64 R, int m, long long i0, long long i1, double *out){
    long long nn = i1 - i0; double *sh = mmap(NULL, nn * sizeof(double), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    pid_t pids[64]; int nw = NWORK; fflush(stdout); fflush(stderr);
    for (int w = 0; w < nw; w++){ pid_t p = fork(); if (p < 0) exit(4);
        if (p == 0){
            int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
            u64 *sub = malloc(NE * sizeof(u64)); int ns2 = 0; for (int i = 0; i < NE; i++) if (!(E[i] & ~(K | R))) sub[ns2++] = E[i];
            EL = sub; NEL = ns2; DFS_MAX_M = BETDFS; if (!BETDFS) enum_ctx_set(K, R, sub, ns2); u64 seed = 0xC0FFEEULL ^ K;
            for (long long i = i0 + w; i < i1; i += nw){
                u64 st = mix(seed ^ (0x51ED27ULL * (u64)(i + 1))), X;
                while (1){ int p2[64]; memcpy(p2, cards, n * sizeof(int)); X = 0;
                    for (int j = 0; j < m; j++){ st = mix(st); int rr = j + (int)(st % (u64)(n - j)); int t = p2[j]; p2[j] = p2[rr]; p2[rr] = t; X |= 1ULL << p2[j]; }
                    u64 KX = K | X; int win = 0; for (int e = 0; e < ns2; e++) if (!(sub[e] & ~KX)){ win = 1; break; }
                    if (!win) break; }
                sh[i - i0] = V1(K | X, R & ~X, NULL); }
            _exit(0); }
        pids[w] = p; }
    for (int w = 0; w < nw; w++){ int st; waitpid(pids[w], &st, 0); if (!WIFEXITED(st) || WEXITSTATUS(st)){ fprintf(stderr, "bet worker failed\n"); exit(4); } }
    memcpy(out, sh, nn * sizeof(double)); munmap(sh, nn * sizeof(double));
}
static long long BET_DEEP = 131072;
// continue the bet in parallel batches; lambda fixed per batch from earlier samples only (predictable)
static void bet_deep(u64 K, u64 R, int m, double p0, double best, ActRes *r){
    double thr = (best - p0) / (1 - p0); if (thr <= 0 || thr >= 1) return;
    double target = log(1 / CERT_DELTA), cap = 0.5 / (1 - thr), pm = thr, pv = 0.25, pw = 1;
    static double buf[1 << 16];
    while (r->n < BET_DEEP && r->status != 3){
        double est = p0 + (1 - p0) * r->s / r->n; if (est > best - 0.002) break;
        long long b = r->n; if (b > 16384) b = 16384; if (b > BET_DEEP - r->n) b = BET_DEEP - r->n;
        double i = r->n, mu_hat = (r->s + pw * pm) / (i + pw), var_hat = (r->s2 + pw * (pv + pm * pm)) / (i + pw) - mu_hat * mu_hat;
        if (var_hat < 1e-4) var_hat = 1e-4;
        double g = thr - mu_hat, lam = g > 0 ? g / (var_hat + g * g) : 0; if (lam > cap) lam = cap;
        bet_values(K, R, m, r->n, r->n + b, buf);
        for (long long j = 0; j < b; j++){ double x = buf[j];
            r->logcap += log1p(lam * (thr - x)); r->s += x; r->s2 += x * x; r->n++; cert_samples++;
            if (r->logcap >= target){ r->status = 3; break; } }
    }
    r->est = p0 + (1 - p0) * r->s / r->n; r->ub = r->logcap;
}
static void screen_parallel(Cand *a, int na, u64 R, double best, ActRes *res){
    ActRes *sh = mmap(NULL, (na + 1) * sizeof(ActRes) + 64, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    volatile int *ctr = (int*)(sh + na + 1); long long *smp = (long long*)(ctr + 2); *ctr = 0; *smp = 0;
    int nw = NWORK < na ? NWORK : na; if (nw < 1) nw = 1; pid_t pids[64];
    fflush(stdout); fflush(stderr);
    for (int w = 0; w < nw; w++){ pid_t p = fork(); if (p < 0){ perror("fork"); exit(4); }
        if (p == 0){ cert_samples = 0; int i;
            while ((i = __atomic_fetch_add(ctr, 1, __ATOMIC_RELAXED)) < na) act_screen(a[i].K, R, a[i].m, a[i].ub, best, &sh[i]);
            __atomic_fetch_add(smp, cert_samples, __ATOMIC_RELAXED); _exit(0); }
        pids[w] = p; }
    for (int w = 0; w < nw; w++){ int st; waitpid(pids[w], &st, 0); if (!WIFEXITED(st) || WEXITSTATUS(st)){ fprintf(stderr, "screen worker failed\n"); exit(4); } }
    memcpy(res, sh, na * sizeof(ActRes)); cert_samples += *smp;
    munmap(sh, (na + 1) * sizeof(ActRes) + 64);
}
static double exact2_cert(u64 H, u64 *bestK, int *n_exact, int *n_pruned_cat, int *n_pruned_full, int verbose){
    u64 R = ((1ULL << NT) - 1) & ~H;
    *n_exact = *n_pruned_cat = *n_pruned_full = 0;
    for (int i = 0; i < NE; i++) if ((E[i] & ~H) == 0){ *bestK = H; return 1.0; }
    int hi[16], hs = 0; for (int c = 0; c < 64; c++) if (H >> c & 1) hi[hs++] = c;
    int stabH[200], nsh = 0; for (int g = 0; g < NG; g++) if (gimg(g, H) == H) stabH[nsh++] = g;
    static Cand cs[1024]; int nc = 0;
    for (int kl = 0; kl < (1 << hs) - 1; kl++){
        int k = __builtin_popcount(kl); if (k < hs - 5) continue;
        u64 K = 0; for (int j = 0; j < hs; j++) if (kl >> j & 1) K |= 1ULL << hi[j];
        Rm = R; Ncur = pc(R); cs[nc].K = K; cs[nc].m = hs - k; cs[nc].ub = P_dp(K, hs - k); nc++; }
    qsort(cs, nc, sizeof(Cand), cmp_cand);
    static Cand a[1024]; int na = 0;                      // drop Stab(H)-equivalent duplicates
    for (int i = 0; i < nc; i++){ int dup = GROUPS && copy_canon(cs[i].K, H, NULL) != cs[i].K;   // copy-swapped keep
        for (int q = 0; q < nsh && !dup; q++){ u64 y = gimg(stabH[q], cs[i].K); if (GROUPS) y = copy_canon(y, H, NULL);
            if (y != cs[i].K) for (int j = 0; j < na; j++) if (a[j].K == y){ dup = 1; break; } }
        if (!dup) a[na++] = cs[i]; }
    *n_exact = *n_pruned_cat = *n_pruned_full = 0;
    double best = -1; static ActRes res[1024]; static char solved[1024];
    memset(solved, 0, sizeof solved);
    int first = 0, need_screen = 1;
    while (1){
        int pick = -1;
        if (first == 0){ pick = 0; first = 1; }
        else if (!need_screen){                    // incumbent unchanged: next survivor by estimate, no rescreen
            double be = -1; for (int i = 0; i < na; i++) if (!solved[i] && res[i].est > be){ be = res[i].est; pick = i; }
            if (pick < 0) break;
        } else {
            // screen every unresolved action against the current incumbent
            static Cand pend[1024]; static int pidx[1024]; int np = 0;
            for (int i = 0; i < na; i++) if (!solved[i]){ pend[np] = a[i]; pidx[np++] = i; }
            if (!np) break;
            double t0 = now(); static ActRes pr[1024]; screen_parallel(pend, np, R, best, pr);
            double bestest = -1;
            double t1 = now(); int ndeep = 0;
            for (int j = 0; j < np; j++) if (!pr[j].status && pr[j].n > 0){ ndeep++; bet_deep(pend[j].K, R, pend[j].m, pend[j].ub, best, &pr[j]); }
            if (verbose) fprintf(stderr, "   phase1 %.2fs, deep %d actions %.2fs\n", t1 - t0, ndeep, now() - t1);
            for (int j = 0; j < np; j++){ int i = pidx[j]; res[i] = pr[j];
                if (pr[j].status){ solved[i] = 1;
                    if (pr[j].status == 1) (*n_pruned_cat)++; else if (pr[j].status == 2) (*n_pruned_full)++; else cert_pruned++;
                    if (verbose && pr[j].status == 3) fprintf(stderr, "   K %llu keep %2d cards  p0 %.4f  CERT-pruned  ub %.6f  n %lld\n", (unsigned long long)a[i].K, 8 - a[i].m, a[i].ub, pr[j].ub, pr[j].n); }
                else if (pr[j].est > bestest){ bestest = pr[j].est; pick = i; } }
            if (verbose) fprintf(stderr, "   screened %d actions in %.2fs, %d survive\n", np, now() - t0, pick < 0 ? 0 : 1);
            if (pick < 0) break;
        }
        // solve the most promising survivor exhaustively (parallel over draws)
        u64 K = a[pick].K; int m = a[pick].m;
        int stab[200], ns = 0; for (int q = 0; q < nsh; q++){ int g = stabH[q]; if (gimg(g, K) == K) stab[ns++] = g; }
        double t0 = now(), pw; double v = exact_chance(H, K, R, m, stab, ns, &pw);
        solved[pick] = 1; (*n_exact)++;
        if (verbose) fprintf(stderr, "   K %llu keep %2d cards  p0 %.4f  |Stab| %3d  value %.6f  (%.1fs)\n", (unsigned long long)K, 8 - m, a[pick].ub, ns, v, now() - t0);
        if (v > best){ best = v; *bestK = K; need_screen = 1; } else need_screen = 0;
    }
    return best;
}

// Exact 2-discard solve of opening H: actions in p0 order (the first gives the incumbent), Stab(H)-duplicates
// skipped, then pruned by catUB(m+5) and the see-ahead bound P_dp(K, m+5); survivors solved exhaustively.
static double exact2(u64 H, u64 *bestK, int *n_exact, int *n_pruned_cat, int *n_pruned_full, int verbose){
    if (CERT_DELTA > 0) return exact2_cert(H, bestK, n_exact, n_pruned_cat, n_pruned_full, verbose);
    u64 R = ((1ULL << NT) - 1) & ~H;
    *n_exact = *n_pruned_cat = *n_pruned_full = 0;
    for (int i = 0; i < NE; i++) if ((E[i] & ~H) == 0){ *bestK = H; return 1.0; }
    int hi[16], hs = 0; for (int c = 0; c < 64; c++) if (H >> c & 1) hi[hs++] = c;
    int stabH[200], nsh = 0;
    for (int g = 0; g < NG; g++) if (gimg(g, H) == H) stabH[nsh++] = g;
    Cand cs[1024]; int nc = 0;
    Rm = R; Ncur = pc(R);
    for (int kl = 0; kl < (1 << hs) - 1; kl++){
        int k = __builtin_popcount(kl); if (k < hs - 5) continue;
        u64 K = 0; for (int j = 0; j < hs; j++) if (kl >> j & 1) K |= 1ULL << hi[j];
        Rm = R; Ncur = pc(R);
        cs[nc].K = K; cs[nc].m = hs - k; cs[nc].ub = P_dp(K, hs - k); nc++;     // p0: order only
    }
    qsort(cs, nc, sizeof(Cand), cmp_cand);
    double best = -1; *n_exact = *n_pruned_cat = *n_pruned_full = 0;
    for (int i = 0; i < nc; i++){
        u64 K = cs[i].K; int m = cs[i].m;
        // symmetric keeps: an action equivalent (under Stab(H)) to one already handled has the same value
        int dup = GROUPS && copy_canon(K, H, NULL) != K;
        for (int q = 0; q < nsh && !dup; q++){ u64 y = gimg(stabH[q], K); if (GROUPS) y = copy_canon(y, H, NULL);
            if (y != K) for (int j = 0; j < i; j++) if (cs[j].K == y){ dup = 1; break; } }
        if (dup) continue;
        if (best >= 0){
            Rm = R; Ncur = pc(R);
            double cub = catUB(K, m + 5, best);          // clairvoyant bound, split by category (cheap)
            if (cub <= best){ (*n_pruned_cat)++; continue; }
            Rm = R; Ncur = pc(R);
            double ub = P_see(K, m + 5);                 // clairvoyant bound (exact)
            if (ub <= best){ (*n_pruned_full)++; continue; }
        }
        int stab[200], ns = 0;
        for (int q = 0; q < nsh; q++){ int g = stabH[q]; if (gimg(g, K) == K) stab[ns++] = g; }
        double t0 = now(), pw;
        double v = exact_chance(H, K, R, m, stab, ns, &pw);
        (*n_exact)++;
        if (verbose) fprintf(stderr, "   K %llu keep %2d cards  p0 %.4f  |Stab| %3d  value %.6f  (%.1fs)\n", (unsigned long long)K, 8 - m, cs[i].ub, ns, v, now() - t0);
        if (v > best){ best = v; *bestK = K; }
    }
    return best;
}

// ======================================================================= drivers
static void random_state(int hand, int removed, u64 *H, u64 *R){
    int p[64]; for (int i = 0; i < NT; i++) p[i] = i;
    for (int i = NT - 1; i > 0; i--){ int j = xr() % (i + 1); int t = p[i]; p[i] = p[j]; p[j] = t; }
    *H = 0; *R = 0;
    for (int i = 0; i < hand; i++) *H |= 1ULL << p[i];
    for (int i = hand + removed; i < NT; i++) *R |= 1ULL << p[i];
}

int main(int argc, char **argv){
    if (argc < 3){ fprintf(stderr,
        "usage: v2 <deck.prob> <mode> ...   (see HANDOFF.md for arguments)\n"
        "  checks:  validate n hand | catcheck n | dp1check n | cvcheck n\n"
        "  V1:      query [topk] < 'H R' lines | bench_v1 n hand removed [topk] [dfsmax]\n"
        "  exact:   exactK H K | exact2 [v] < opening masks          (need <deck>.grp)\n"
        "  approx:  race d {shortlist n0 nmax proxy_extra z}x(d-1) v1topk < opening masks\n"
        "           evalK <race args> < 'H K1 K2 ...' lines              (paired values of keeps)\n"
        "  data:    vsample H K n\n"
        "  env:     THREADS CERT BET_MAXN COND RACE_DUMP PROGRESS DFSMAX NOCAT CATPROF NODP1\n"
        "           race: RACE_R RACE_BUDGET RACE_SH RACE_TOPN RESCORE RESCORE_IN RACE_CV RACE_ADAPT SEED (HANDOFF 4)\n"); return 1; }
    load(argv[1]); const char *mode = argv[2];
    if (getenv("CATPROF")) CATPROF = 1;
    if (getenv("NODP1")) USE_DP1 = 0;
    if (getenv("RACE_BUDGET")) RACE_BUDGET = atof(getenv("RACE_BUDGET"));
    if (getenv("RACE_FRAC")) RACE_FRAC = atof(getenv("RACE_FRAC"));
    if (getenv("RACE_INC")) RACE_INC = atoi(getenv("RACE_INC"));
    if (getenv("RACE_PROXY_TOP")) RACE_PROXY_TOP = atoi(getenv("RACE_PROXY_TOP"));
    if (getenv("RACE_SH")) RACE_SH = atoi(getenv("RACE_SH"));
    if (getenv("RACE_CV")) RACE_CV = atoi(getenv("RACE_CV"));
    if (getenv("RACE_POOL")) RACE_POOL = atoi(getenv("RACE_POOL"));
    if (getenv("RACE_ADAPT")) RACE_ADAPT = atoi(getenv("RACE_ADAPT"));
    if (getenv("ADAPT_Z")) ADAPT_Z = atof(getenv("ADAPT_Z"));
    if (getenv("ADAPT_EPS")) ADAPT_EPS = atof(getenv("ADAPT_EPS"));
    if (getenv("ADAPT_EOC")) ADAPT_EOC = atof(getenv("ADAPT_EOC"));
    if (getenv("ADAPT_MIN")) ADAPT_MIN = atoi(getenv("ADAPT_MIN"));
    if (getenv("RACE_CVM")) CV_M = atoi(getenv("RACE_CVM"));
    if (getenv("RACE_TOPN")){ RACE_TOPN = atoi(getenv("RACE_TOPN")); if (RACE_TOPN < 1) RACE_TOPN = 1; if (RACE_TOPN > 8) RACE_TOPN = 8; }
    if (getenv("RESCORE")) RESCORE_TOP = atoi(getenv("RESCORE"));
    if (getenv("RESCORE_IN")) RESCORE_IN = atoi(getenv("RESCORE_IN"));
    if (getenv("LAZYPROXY")) LAZYPROXY = atoi(getenv("LAZYPROXY"));
    if (getenv("LAZYTOP")) LAZYTOP = atoi(getenv("LAZYTOP"));
    if (getenv("LEAFCACHE")) LEAFCACHE = atoi(getenv("LEAFCACHE"));
    if (getenv("RACEPROXY_DP")) RACEPROXY_DP = atoi(getenv("RACEPROXY_DP"));
    if (getenv("LAZYV1")) LAZYV1 = atoi(getenv("LAZYV1"));
    if (getenv("SEEIE")) SEEIE = atoi(getenv("SEEIE"));
    if (getenv("BETDFS")) BETDFS = atoi(getenv("BETDFS"));
    if (getenv("BET_MAXN")) BET_MAXN = atoll(getenv("BET_MAXN"));
    if (getenv("CERT")) CERT_DELTA = atof(getenv("CERT"));
    if (getenv("SUFCUT")) SUFCUT = atoi(getenv("SUFCUT")); if (SUFCUT > 9) SUFCUT = 9;   // key: 10 bits/rank, 128 bits total
    if (getenv("THREADS")) NWORK = atoi(getenv("THREADS")); if (NWORK < 1) NWORK = 1; if (NWORK > 64) NWORK = 64;
    if (!strcmp(mode, "validate")){                    // DP vs DFS on random keeps
        int n = atoi(argv[3]), hand = atoi(argv[4]); double md = 0; int done = 0;
        while (done < n){
            u64 H, R; random_state(hand, xr() % 6, &H, &R);
            if (set_state(H, R)) continue;
            int m = 1 + xr() % 5; u64 K = 0; int k = 0;
            for (int c = 0; c < 64 && k < hand - m; c++) if ((H >> c & 1) && (xr() & 1)){ K |= 1ULL << c; k++; }
            for (int c = 0; c < 64 && k < hand - m; c++) if ((H >> c & 1) && !(K >> c & 1)){ K |= 1ULL << c; k++; }
            double a = P_dp(K, m), b = P_dfs(K, m), c3 = P_ie(K, m); if (fabs(a - b) > md) md = fabs(a - b); if (fabs(c3 - b) > md) md = fabs(c3 - b);
            if (fabs(c3 - b) > 1e-12){ printf("IE MISMATCH m=%d ie=%.12f dfs=%.12f\n", m, c3, b); return 1; }
            if (fabs(a - b) > 1e-12){ printf("MISMATCH m=%d dp=%.12f dfs=%.12f H=%" PRIu64 " K=%" PRIu64 " R=%" PRIu64 "\n", m, a, b, H, K, R); return 1; }
            done++;
        }
        printf("validate: %d keeps, max |dp-dfs| = %.2e\n", n, md);
        fprintf(stderr, "validate: P_ie pair corrections %lld, P_dp fallbacks %lld\n", ie_pair, ie_fallback);
    } else if (!strcmp(mode, "query")){                // "H R" lines -> exact V1
        if (argc > 3) TOPK = atoi(argv[3]);
        if (getenv("NOCAT")) USE_CATUB = 0;
        u64 H, R, K; while (scanf("%" SCNu64 " %" SCNu64, &H, &R) == 2){ double v = V1(H, R, &K); printf("%.12f %" PRIu64 "\n", v, K); }
    } else if (!strcmp(mode, "race")){                 // d, then per depth 2..d: shortlist n0 nmax proxy_extra z ; then v1topk
        int d = atoi(argv[3]), a = 4; COND = getenv("COND") != NULL;
        for (int q = 2; q <= d; q++){ RC[q].shortlist = atoi(argv[a++]); RC[q].n0 = atoi(argv[a++]); RC[q].nmax = atoi(argv[a++]);
            RC[q].proxy_extra = atoi(argv[a++]); RC[q].z = atof(argv[a++]); }
        RC[1].v1topk = atoi(argv[a++]);
        u64 H, seed0 = getenv("SEED") ? strtoull(getenv("SEED"), 0, 10) : 4242;
        int withR = getenv("RACE_R") != NULL;                // RACE_R=1: stdin "H R" pairs (any draw pile, e.g. mid-round)
        while (scanf("%" SCNu64, &H) == 1){
            u64 R = ((1ULL << NT) - 1) & ~H, K = 0; int nu = 0; race_v1 = 0; RACE_NTOP = 0; RACE_SE = RACE_RAW = 0; RACE_NRS = 0;
            if (withR && scanf("%" SCNu64, &R) != 1) break;
            double t0 = now(); double v = race(H, R, d, seed0, &K, &nu);
            if (RESCORE_TOP) printf("%" PRIu64 " %.6f %" PRIu64 " %.3f %d %lld se %.6f raw %.6f nrs %d\n", H, v, K, now() - t0, nu, race_v1, RACE_SE, RACE_RAW, RACE_NRS);
            else printf("%" PRIu64 " %.6f %" PRIu64 " %.3f %d %lld\n", H, v, K, now() - t0, nu, race_v1);
            if (RACE_NTOP > 1){ printf("top"); for (int j = 0; j < RACE_NTOP; j++) printf(" %" PRIu64 " %.6f %.6f", RACE_TK[j], RACE_TV[j], RACE_TSE[j]); printf("\n"); }
            fflush(stdout);
        }
    } else if (!strcmp(mode, "evalK")){                // race args, then stdin lines "H K1 K2 ...": value of each keep under the
        int d = atoi(argv[3]), a = 4; COND = getenv("COND") != NULL;   // race policy below it, on common fresh draws (paired)
        for (int q = 2; q <= d; q++){ RC[q].shortlist = atoi(argv[a++]); RC[q].n0 = atoi(argv[a++]); RC[q].nmax = atoi(argv[a++]);
            RC[q].proxy_extra = atoi(argv[a++]); RC[q].z = atof(argv[a++]); }
        RC[1].v1topk = atoi(argv[a++]);
        int n = getenv("NEVAL") ? atoi(getenv("NEVAL")) : 1024; if (n < 2) n = 2; if (n > 1 << 16) n = 1 << 16;   // val[][] holds 2^16
        u64 seed = getenv("SEED") ? strtoull(getenv("SEED"), 0, 10) : 777;
        char line[4096];
        while (fgets(line, sizeof line, stdin)){
            u64 v[32]; int nv = 0; char *pp = line, *e;
            while (nv < 32){ u64 x = strtoull(pp, &e, 10); if (e == pp) break; v[nv++] = x; pp = e; }
            if (nv < 2) continue;
            u64 H = v[0], R = ((1ULL << NT) - 1) & ~H; double t0 = now();
            if (getenv("RACE_R")){ if (nv < 3) continue; R = v[1]; for (int k = 1; k + 1 < nv; k++) v[k] = v[k + 1]; nv--; }   // "H R K1 K2 ..."
            static double val[32][1 << 16], cvl[1 << 16]; int *ia = calloc(n, sizeof(int)), *is_ = malloc(n * sizeof(int));
            for (int i = 0; i < n; i++) is_[i] = i;
            if (RACE_CV) CV_TOPD = d;                              // control variate on the keeps' samples
            pool_start(R, d);                                      // persistent workers for all keeps of this line
            for (int k = 1; k < nv; k++){ Cand c; c.K = v[k]; c.m = pc(H) - pc(v[k]); c.lvl = 0;
                Rm = R; Ncur = pc(R);                              // sampling below changes Rm (serial path)
                c.ub = COND ? P_see(c.K, c.m) : 0; double cmu = RACE_CV ? P_see(c.K, c.m + cv_m(d)) : 0; Rm = R; Ncur = pc(R);
                if (NWORK > 1){ RP_CV = cvl; race_parallel(&c, ia, is_, n, R, d, seed, val[k], 1); RP_CV = NULL; }
                else for (int i = 0; i < n; i++){ val[k][i] = sample_value(c.K, R, c.m, d, seed, i); cvl[i] = LAST_C; }
                if (COND) for (int i = 0; i < n; i++){ val[k][i] = c.ub + (1 - c.ub) * val[k][i]; cvl[i] = c.ub + (1 - c.ub) * cvl[i]; }
                if (RACE_CV){ double mv = 0, mc = 0, sxy = 0, sxx = 0; for (int i = 0; i < n; i++){ mv += val[k][i]; mc += cvl[i]; } mv /= n; mc /= n;
                    for (int i = 0; i < n; i++){ sxy += (cvl[i] - mc) * (val[k][i] - mv); sxx += (cvl[i] - mc) * (cvl[i] - mc); }
                    double b = sxx > 1e-12 * n ? sxy / sxx : 0; for (int i = 0; i < n; i++) val[k][i] -= b * (cvl[i] - cmu); } }
            pool_stop();
            printf("%" PRIu64, H);
            for (int k = 1; k < nv; k++){ double mu = 0, sq = 0, dm = 0, dq = 0;
                for (int i = 0; i < n; i++){ double x = val[k][i], y = x - val[1][i]; mu += x; sq += x*x; dm += y; dq += y*y; }
                mu /= n; dm /= n;
                printf("  K%d %" PRIu64 " %.6f se %.6f diff %+.6f se %.6f", k, v[k], mu, sqrt(fmax(sq/n - mu*mu, 0)/(n-1)), dm, sqrt(fmax(dq/n - dm*dm, 0)/(n-1))); }
            printf("  %.1fs\n", now() - t0); fflush(stdout); free(ia); free(is_);
        }
    } else if (!strcmp(mode, "cvcheck")){              // n : exact count control (m' = 1, 2) vs P_see on random states
        int n = argc > 3 ? atoi(argv[3]) : 2000; long long tested = 0;
        for (int it = 0; it < n; it++){
            u64 H, R; random_state(8, xr() % 6, &H, &R);
            for (int q = 1; q <= 2; q++){ Rm = R; Ncur = pc(R); double a = cv_count(H, R, q), b = P_see(H, q);
                if (fabs(a - b) > 1e-12){ printf("MISMATCH H %" PRIu64 " R %" PRIu64 " m' %d count %.12f P_see %.12f\n", H, R, q, a, b); return 1; }
                tested++; } }
        printf("cvcheck: %lld cases, count == P_see\n", tested);
    } else if (!strcmp(mode, "catcheck")){             // fast category DPs vs the same categories on the full-card path
        int n = atoi(argv[3]); double md = 0;
        for (int t = 0; t < n; t++){
            u64 H, R; random_state(8, xr() % 6, &H, &R); Rm = R; Ncur = pc(R);
            int m = 1 + xr() % 8; u64 K = 0; int k = 0;
            for (int c = 0; c < 64 && k < 8 - (m > 5 ? 5 : m); c++) if ((H >> c & 1) && (xr() & 1)){ K |= 1ULL << c; k++; }
            for (int cat = 1; cat < 64; cat <<= 1){
                CAT = cat; double fast = P_dp(K, m);
                CAT = cat | 0x40;     // bit 6 set disables the blank-lumping shortcuts but keeps the same category
                double slow = P_dp(K, m);
                if (fabs(fast - slow) > md) md = fabs(fast - slow);
            }
        }
        CAT = 0x3f; printf("catcheck: %d keeps x 6 categories, max diff %.2e\n", n, md);
    } else if (!strcmp(mode, "dp1check")){             // P_dp1 vs generic P_dp (shortcuts off) on every cached category
        int n = atoi(argv[3]); double md = 0; long long tests = 0;
        int cats[11] = {1, 2, 4, 8, 0x10, 0x20, 0x30, 0x31, 0x32, 0x34, 0x38};
        for (int t = 0; t < n; t++){
            u64 H, R; int hs = 8 + (xr() % 3 == 0 ? 2 : 0); random_state(hs, xr() % 8, &H, &R); Rm = R; Ncur = pc(R);
            int m = 1 + xr() % 10; u64 K = 0; int k = 0, maxk = hs - (m > 5 ? 5 : m);
            for (int c = 0; c < 64 && k < maxk; c++) if ((H >> c & 1) && (xr() & 1)){ K |= 1ULL << c; k++; }
            for (int ci = 0; ci < 11; ci++){
                CAT = cats[ci]; double fast = P_dp1(K, m);
                CAT = cats[ci] | 0x40; double slow = P_dp(K, m); tests++;
                if (fabs(fast - slow) > md) md = fabs(fast - slow);
                if (fabs(fast - slow) > 1e-12){ printf("MISMATCH cat %x m %d K %llu R %llu fast %.12f slow %.12f\n", cats[ci], m, (unsigned long long)K, (unsigned long long)R, fast, slow); return 1; }
            }
        }
        CAT = 0x3f; printf("dp1check: %lld tests, max diff %.2e\n", tests, md);
    } else if (!strcmp(mode, "vsample")){             // H K n : unconditional draws -> "X win V1" lines (DFS_MAX_M=3)
        u64 H = strtoull(argv[3],0,10), K = strtoull(argv[4],0,10), R = ((1ULL << NT) - 1) & ~H; long long nn = atoll(argv[5]);
        int m = pc(H) - pc(K), cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
        xr_state = 12345;
        for (long long i = 0; i < nn; i++){ int p[64]; memcpy(p, cards, n * sizeof(int)); u64 X = 0;
            for (int j = 0; j < m; j++){ int r = j + (int)(xr() % (u64)(n - j)); int t = p[j]; p[j] = p[r]; p[r] = t; X |= 1ULL << p[j]; }
            int win = 0; for (int e = 0; e < NE; e++) if (!(E[e] & ~(K | X))){ win = 1; break; }
            double v = win ? 1.0 : V1(K | X, R & ~X, NULL);
            printf("%llu %d %.9f\n", (unsigned long long)X, win, v); }
    } else if (!strcmp(mode, "exactK")){               // H K : exact value of one action (2 discards)
        load_group(argv[1]); u64 H = strtoull(argv[3],0,10), K = strtoull(argv[4],0,10), R = ((1ULL << NT) - 1) & ~H;
        DFS_MAX_M = getenv("DFSMAX") ? atoi(getenv("DFSMAX")) : 0;
        int st[200], ns = 0; for (int g = 0; g < NG; g++) if (gimg(g, H) == H && gimg(g, K) == K) st[ns++] = g;
        double t0 = now(), pw; double v = exact_chance(H, K, R, pc(H) - pc(K), st, ns, &pw);
        printf("value %.9f  p_immediate %.6f  |Stab| %d  orbits %lld  V1 calls %lld  %.1fs  cat cache hit %.0f%%\n", v, pw, ns, ex_orbits, ex_v1, now() - t0, 100.0*cat_hits/(cat_hits+cat_miss+1e-9));
        if (CATPROF) printf("  pair (F_a or F_b or U): calls %lld miss %lld\n", pair_calls, pair_miss);
        if (CATPROF) printf("  suffix memo (cut %d): calls %lld miss %lld\n", SUFCUT, suf_calls, suf_miss);
        if (CATPROF) for (int w = 0; w < 9; w++) if (cp_calls[w]) printf("  cat %d: calls %lld miss %lld (%.1f%%) dp-states %lld time %.2fs (%.1f us/miss)\n", w, cp_calls[w], cp_miss[w], 100.0*cp_miss[w]/cp_calls[w], cp_states[w], cp_time[w], 1e6*cp_time[w]/(cp_miss[w]+1e-9));
    } else if (!strcmp(mode, "exact2")){               // exact value of openings (stdin masks) with 2 discards
        load_group(argv[1]); int verbose = argc > 3; DFS_MAX_M = 0;
        if (getenv("DFSMAX")) DFS_MAX_M = atoi(getenv("DFSMAX"));
        u64 H;
        while (scanf("%" SCNu64, &H) == 1){
            u64 K; int ne, pc1, pc2; double t0 = now(); ex_v1 = ex_orbits = 0;
            cert_pruned = 0; cert_samples = 0;
            double v = exact2(H, &K, &ne, &pc1, &pc2, verbose);
            printf("%" PRIu64 " %.9f %" PRIu64 " %.1fs exact_actions=%d pruned_cat=%d pruned_full=%d orbits=%lld v1=%lld", H, v, K, now() - t0, ne, pc1, pc2, ex_orbits, ex_v1);
            if (CERT_DELTA > 0) printf(" cert_delta=%g cert_pruned=%d cert_samples=%lld", CERT_DELTA, cert_pruned, cert_samples);
            printf("\n");
            fflush(stdout);
        }
    } else if (!strcmp(mode, "bench_v1")){             // n random states: time + values, written to stdout
        int n = atoi(argv[3]), hand = atoi(argv[4]), removed = atoi(argv[5]); TOPK = argc > 6 ? atoi(argv[6]) : 0;
        if (argc > 7) DFS_MAX_M = atoi(argv[7]);
        if (getenv("NOCAT")) USE_CATUB = 0;
        double t0 = now(), sum = 0;
        for (int t = 0; t < n; t++){ u64 H, R; random_state(hand, removed, &H, &R); double v = V1(H, R, NULL); sum += v; printf("%.12f\n", v); }
        fprintf(stderr, "bench_v1 topk=%d: %d states, %.3f ms/state, mean %.5f, exact keeps/state %.1f, cat bounds/state %.1f, cat cache hit %.0f%%\n",
                TOPK, n, 1000 * (now() - t0) / n, sum / n, (double)v1_evals / (v1_calls ? v1_calls : 1), (double)catub_calls / (v1_calls ? v1_calls : 1), 100.0 * cat_hits / (cat_hits + cat_miss + 1e-9));
    } else {
        fprintf(stderr, "unknown mode %s\n", mode); return 1;
    }
    return 0;
}
