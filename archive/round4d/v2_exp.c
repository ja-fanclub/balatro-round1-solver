// Balatro round-1 solver core (single-copy decks: Standard, Painted, Abandoned, Plasma).
//
// Exact pieces
//   P_dp(K,m)  : P(K u Y contains a winner), Y = uniform m-subset of R. Rank sweep A..2 whose
//                state holds exactly what can still decide a win (per-suit count/top-5 sum/
//                low straight-flush run, best trips/pair chips, straight run, cards drawn).
//                Works for any m (also m+5(d-1) for upper bounds).
//   P_dfs(K,m) : independent-set counting (the v1 method), kept as a cross-check.
//   V1(H,R)    : max over keeps, with three exact prunings:
//                  - junk-keep dominance (a kept card in no usable edge -> discard it instead),
//                  - union bound per keep from a subset-sum table (no per-keep edge scan),
//                  - keeps evaluated in decreasing bound order, stop when bound <= incumbent.
//   Vd(H,R,d)  : max over keeps of E_X V_{d-1}; chance nodes exact or sampled, actions ordered
//                and cut by UB_d(K) = P_dp(K, m + 5(d-1)) (a clairvoyant bound).
//
// Approximation knobs (for the accuracy/compute study): top-k keeps at the last layer,
// samples per chance node at each depth, action shortlist size at each depth.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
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
static int trank[64], tsuit[64];
static int byRS[15][4];
static u64 *E;
static u64 *EL; static int NEL;                // edge list scanned by set_state (all edges, or a per-action subset)
static double Cb[80][80];
static int chipOf(int r){ return r <= 10 ? r : (r == 14 ? 11 : 10); }
static int pc(u64 x){ return __builtin_popcountll(x); }

static void load(const char *path){
    FILE *f = fopen(path, "r"); if (!f){ perror(path); exit(1); }
    if (fscanf(f, "%d %d %d", &NT, &NE, &RULE) != 3) exit(1);
    memset(byRS, -1, sizeof byRS);
    for (int i = 0; i < NT; i++){ int r, s, c; if (fscanf(f, "%d %d %d", &r, &s, &c) != 3) exit(1);
        trank[i] = r; tsuit[i] = s; byRS[r][s] = i; }
    E = malloc(NE * sizeof(u64));
    for (int i = 0; i < NE; i++) if (fscanf(f, "%lu", &E[i]) != 1) exit(1);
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
long long dp_states = 0, dp_calls = 0;

static int CAT = 0x3f;            // bits 0-3: flush/SF in suit s; bit 4: rank hands (FH, quads, trips, two pair); bit 5: straights
static double P_dp(u64 K, int m){
    if (m > Ncur) return 0;
    const int useRank = CAT >> 4 & 1, useStr = CAT >> 5 & 1;
    int kmask[15] = {0}, rmask[15] = {0};
    for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++){ int t = byRS[r][s]; if (t < 0) continue;
        if (K >> t & 1) kmask[r] |= 1 << s; else if (Rm >> t & 1) rmask[r] |= 1 << s; }
    int Kb[4][16], Rb[4][16], Rall[16];      // cards at ranks strictly below r
    for (int s = 0; s < 4; s++){ Kb[s][2] = Rb[s][2] = 0; }
    Rall[2] = 0;
    for (int r = 3; r <= 15; r++){ for (int s = 0; s < 4; s++){
            Kb[s][r] = Kb[s][r-1] + (kmask[r-1] >> s & 1); Rb[s][r] = Rb[s][r-1] + (rmask[r-1] >> s & 1); }
        Rall[r] = Rall[r-1] + pc(rmask[r-1]); }
    // Explicit suits (EXP) are enumerated card by card; cards of other suits are either counted per
    // rank (they still matter for rank/straight categories) or, if nothing they could affect is
    // tracked, lumped into one blank pool. Bit 6 of CAT disables these shortcuts (for testing).
    int EXP = (CAT & 0x40) ? 15 : (CAT & 15);
    int othersCount = !(CAT & 0x40) && (CAT & 0x30) && EXP != 15;
    if (!othersCount && EXP != 15){
        int other = 0;
        for (int r = 2; r <= 14; r++){ other += pc(rmask[r] & ~EXP); }
        for (int r = 2; r <= 15; r++){ int t = other; for (int q = 0; q < 4; q++) if (EXP >> q & 1) t += Rb[q][r]; Rall[r] = t; }
    }
    int availO[15], rmE[15];
    for (int r = 2; r <= 14; r++){ rmE[r] = rmask[r] & EXP; availO[r] = othersCount ? pc(rmask[r] & ~EXP) : 0; }
    HT *cur = &HA, *nxt = &HB; ht_clear(cur); ht_clear(nxt);
    HMASK = m <= 5 ? (1 << 14) - 1 : (m <= 7 ? (1 << 18) - 1 : HCAP - 1);
    St z; memset(&z, 0, sizeof z); ht_add(cur, pack(&z), 1.0);
    double win = 0;
    dp_calls++;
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
                    if (RULE == 0){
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
                            if (pres >> s & 1){
                                if (ns.cnt[s] < 5){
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
                        for (int s = 0; s < 4; s++) if ((CAT >> s & 1) && (pres >> s & 1) && ns.cnt[s] < 5){ if (++ns.cnt[s] == 5) won = 1; }  // any flush
                    }
                    if (won){ win += wk * binom(Rall[r], left - k); }
                    else {
                        int rem = m - ns.drawn;
                        if (rem <= Rall[r] && r > 2){
                            for (int s = 0; s < 4; s++){
                                int fut = Kb[s][r] + (rem < Rb[s][r] ? rem : Rb[s][r]);
                                if (!(CAT >> s & 1)) continue;
                                if (RULE == 0){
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
                            if (RULE == 0){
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


// ---- P_dp1: same DP as P_dp, specialised for at most one explicitly tracked suit (all cached categories).
// State packed in 29 bits: drawn 4 | grun 3 | anyA 1 | bt 4 | bp 4 | cnt 3 | sum 6 | run 3 | hA 1.
#define H1CAP (1 << 18)
typedef struct { uint32_t key[H1CAP]; double val[H1CAP]; uint32_t stamp[H1CAP]; int list[H1CAP]; int n; uint32_t gen; } HT1;
static HT1 H1A, H1B; static unsigned H1MASK;
static inline void h1_reset(HT1 *h){ h->n = 0; if (++h->gen == 0){ memset(h->stamp, 0, sizeof h->stamp); h->gen = 1; } }
static inline void h1_add(HT1 *h, uint32_t k, double v){
    unsigned i = (unsigned)((k * 0x9E3779B1u) >> 12) & H1MASK;
    while (h->stamp[i] == h->gen){ if (h->key[i] == k){ h->val[i] += v; return; } i = (i + 1) & H1MASK; }
    h->stamp[i] = h->gen; h->key[i] = k; h->val[i] = v; h->list[h->n++] = i;
    if (h->n > (int)(H1MASK + 1) * 3 / 4){ fprintf(stderr, "hash1 table full\n"); exit(2); }
}
#define PK1(dr,gr,aA,bt,bp,cn,su,ru,ha) ((uint32_t)(dr) | (uint32_t)(gr) << 4 | (uint32_t)(aA) << 7 | (uint32_t)(bt) << 8 | (uint32_t)(bp) << 12 | (uint32_t)(cn) << 16 | (uint32_t)(su) << 19 | (uint32_t)(ru) << 25 | (uint32_t)(ha) << 28)
// --- experiment: global node-sharing census (r, state with 'left', suffix below r)
static u64 *SUFSET = NULL; static long long suf_total[16], suf_new[16], suf_total_all = 0, suf_new_all = 0; static int SUFON = -1;
#define SUFCAP (1ULL << 27)
static inline u64 mx(u64 x){ x += 0x9E3779B97F4A7C15ULL; x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL; x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL; return x ^ (x >> 31); }
static int suf_insert(u64 h){ if (!h) h = 1; u64 i = (h * 0x9E3779B97F4A7C15ULL) >> 37;
    while (SUFSET[i]){ if (SUFSET[i] == h) return 0; i = (i + 1) & (SUFCAP - 1); } SUFSET[i] = h; return 1; }
static int layer_max = 0; static long long layer_hist[17]; static double maxabs = 0; static int MAXABS = 0;
static double P_dp1(u64 K, int m){
    if (m > Ncur) return 0;
    const int useRank = CAT >> 4 & 1, useStr = CAT >> 5 & 1;
    const int EXP = CAT & 15, sx = EXP ? __builtin_ctz(EXP) : -1;
    int kmask[15] = {0}, rmask[15] = {0};
    for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++){ int t = byRS[r][s]; if (t < 0) continue;
        if (K >> t & 1) kmask[r] |= 1 << s; else if (Rm >> t & 1) rmask[r] |= 1 << s; }
    int Kb[16], Rb[16], Rall[16];
    Kb[2] = Rb[2] = 0; Rall[2] = 0;
    for (int r = 3; r <= 15; r++){
        Kb[r] = Kb[r-1] + (sx >= 0 ? (kmask[r-1] >> sx & 1) : 0); Rb[r] = Rb[r-1] + (sx >= 0 ? (rmask[r-1] >> sx & 1) : 0);
        Rall[r] = Rall[r-1] + pc(rmask[r-1]); }
    int othersCount = (CAT & 0x30) != 0;
    if (!othersCount){
        int other = 0; for (int r = 2; r <= 14; r++) other += pc(rmask[r] & ~EXP);
        for (int r = 2; r <= 15; r++) Rall[r] = other + Rb[r];
    }
    HT1 *cur = &H1A, *nxt = &H1B; h1_reset(cur); h1_reset(nxt);
    { static int hb = -1; if (hb < 0) hb = getenv("H1BITS") ? atoi(getenv("H1BITS")) : 13;
      H1MASK = m <= 5 ? (1u << hb) - 1 : (m <= 7 ? (1 << 16) - 1 : H1CAP - 1); }
    h1_add(cur, 0, 1.0);
    double win = 0; dp_calls++;
    if (SUFON < 0){ SUFON = getenv("SUFCENSUS") != NULL; if (SUFON) SUFSET = calloc(SUFCAP, sizeof(u64)); }
    u64 suf[16] = {0};                                         // suf[r]: descriptor hash of ranks 2..r (the future at layer r)
    if (SUFON){ u64 h = mx((u64)(CAT & 0x30) ^ ((u64)RULE << 9) ^ 0xABCDEF);
        for (int r = 2; r <= 14; r++){
            int kr = pc(kmask[r]), kS = sx >= 0 ? (kmask[r] >> sx & 1) : 0, rS = sx >= 0 ? (rmask[r] >> sx & 1) : 0, aO = othersCount ? pc(rmask[r] & ~EXP) : 0;
            h = mx(h ^ ((u64)kr | (u64)kS << 4 | (u64)rS << 5 | (u64)aO << 6) ^ (u64)r << 40); suf[r] = h; } }
    for (int r = 14; r >= 2; r--){
        const int ch = chipOf(r), cf = r > 2 ? chipOf(r-1) : 0;
        const int kr = pc(kmask[r]), kS = sx >= 0 ? (kmask[r] >> sx & 1) : 0;
        const int rS = sx >= 0 ? (rmask[r] >> sx & 1) : 0;         // explicit card of suit sx available at r
        const int aO = othersCount ? pc(rmask[r] & ~EXP) : 0;
        for (int it = 0; it < cur->n; it++){
            int slot = cur->list[it]; double w = cur->val[slot]; uint32_t key = cur->key[slot];
            if (SUFON && sx >= 0 && (CAT & 0x30)){ int lf = m - (int)(key & 15);
                u64 hk = mx(suf[r] ^ ((u64)((key & ~15u) | (unsigned)lf) << 20) ^ (u64)r);
                suf_total[r]++; suf_total_all++; if (suf_insert(hk)){ suf_new[r]++; suf_new_all++; } }
            int drawn = key & 15, grun = key >> 4 & 7, anyA = key >> 7 & 1, bt0 = key >> 8 & 15, bp0 = key >> 12 & 15;
            int cnt0 = key >> 16 & 7, sum0 = key >> 19 & 63, run0 = key >> 25 & 7, hA0 = key >> 28 & 1;
            int left = m - drawn;
            for (int e = rS; e >= 0; e--){                          // e: explicit card drawn (0/1)
                for (int kk = 0; kk <= aO; kk++){
                    int k = e + kk; if (k > left) break;
                    double wk = aO ? w * Cb[aO][kk] : w;
                    int nd = drawn + k, c = kr + k, won = 0, pres = kS | e;
                    int bt = bt0, bp = bp0, gr = grun, aA = anyA, cnt = cnt0, sum = sum0, run = run0, hA = hA0;
                    if (RULE == 0){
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
                                if (cnt < 5){
                                    if (cnt == 4){ if (sum + ch >= 40) won = 1; cnt = 5; sum = 0; }
                                    else { cnt++; if (sum < 63) sum += ch; }
                                }
                                if (r <= 9){ run++; if (run >= 5) won = 1; }
                                if (r == 14) hA = 1;
                                if (r == 2 && run >= 4 && hA) won = 1;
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
                        if (sx >= 0 && pres && cnt < 5){ if (++cnt == 5) won = 1; }
                    }
                    if (won){ win += wk * binom(Rall[r], left - k); continue; }
                    int rem = m - nd;
                    if (!(rem <= Rall[r] && r > 2)) continue;
                    if (sx >= 0){
                        int fut = Kb[r] + (rem < Rb[r] ? rem : Rb[r]);
                        if (RULE == 0){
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
                    if (RULE == 0){
                        if (r <= 8) gr = 0;
                        if (bp && 3*cf + 2*bp < 35) bp = 0;
                        if (bt && 3*bt + 2*cf < 35) bt = 0;
                    }
                    h1_add(nxt, PK1(nd, gr, aA, bt, bp, cnt, sum, run, hA), wk);
                }
            }
        }
        dp_states += cur->n; if (cur->n > layer_max) layer_max = cur->n; layer_hist[cur->n < 1024 ? cur->n / 64 : 16]++;
        if (MAXABS){ for (int it = 0; it < nxt->n; it++){ double v = nxt->val[nxt->list[it]]; if (v > maxabs) maxabs = v; } if (win > maxabs) maxabs = win; }
        HT1 *t = cur; cur = nxt; nxt = t; h1_reset(nxt);
    }
    return win / binom(Ncur, m);
}

// ======================================================================= per-state structure
static u64 Hm; static int HS, hidx[16];
static int nrel; static u64 relH[20000], relA[20000]; static unsigned char relAc[20000];
static int relHl[20000];                     // hand part as local mask (bits = positions in hidx)
static double F[1024][6];                    // F[kl][j]: # edges with hand part subset of kl, |deck part| = j
static int U[6][1024];                       // U[m][kl]: union of hand parts subset of kl with |deck part| <= m

// ---- incremental set_state inside one action's enumeration (K fixed, H = K u X, H u R = K u R fixed).
// Base raw table over all edges in K-local coordinates; per draw only edges touching X are corrected.
// F stays exact; U keeps the stale (old) contributions too, i.e. becomes a superset -> junk filter weaker, still exact.
static int ENUM_ON = 0; static u64 ctxK, ctxKR; static int ctxKn, ctxKidx[16];
static double ctxFb[1024][6]; static int ctxUb[6][1024];
static int *ctxEkl, *ctxEj0; static u64 *ctxErest; static int *ctxList[64], ctxListN[64];
static int DFS_MAX_M;
static void enum_ctx_set(u64 K, u64 R, u64 *sub, int ns){
    ctxK = K; ctxKR = K | R; ctxKn = 0; for (int c = 0; c < 64; c++) if (K >> c & 1) ctxKidx[ctxKn++] = c;
    memset(ctxFb, 0, sizeof ctxFb); memset(ctxUb, 0, sizeof ctxUb);
    ctxEkl = malloc(ns * sizeof(int)); ctxEj0 = malloc(ns * sizeof(int)); ctxErest = malloc(ns * sizeof(u64));
    for (int c = 0; c < 64; c++){ ctxListN[c] = 0; ctxList[c] = NULL; }
    for (int i = 0; i < ns; i++){ u64 e = sub[i]; int l = 0; for (int t = 0; t < ctxKn; t++) if (e >> ctxKidx[t] & 1) l |= 1 << t;
        ctxEkl[i] = l; ctxErest[i] = e & ~K; ctxEj0[i] = pc(e & ~K);
        ctxFb[l][ctxEj0[i]] += 1; for (int m = ctxEj0[i]; m < 6; m++) ctxUb[m][l] |= l;
        for (u64 r = e & ~K; r; r &= r - 1) ctxListN[__builtin_ctzll(r)]++; }
    for (int c = 0; c < 64; c++) if (ctxListN[c]){ ctxList[c] = malloc(ctxListN[c] * sizeof(int)); ctxListN[c] = 0; }
    for (int i = 0; i < ns; i++) for (u64 r = ctxErest[i]; r; r &= r - 1){ int c = __builtin_ctzll(r); ctxList[c][ctxListN[c]++] = i; }
    ENUM_ON = !getenv("NOINC");
}
static void enum_ctx_clear(void){ ENUM_ON = 0; free(ctxEkl); free(ctxEj0); free(ctxErest); for (int c = 0; c < 64; c++) free(ctxList[c]); }
#include <mach/mach_time.h>
static double ph_t[6]; static long long ph_n = 0;
static int set_state_inc(u64 H){
    uint64_t T0 = mach_absolute_time();
    u64 X = H & ~ctxK; int posX[64], mapT[1024];
    int kt = 0; for (int j = 0; j < HS; j++){ int c = hidx[j]; if (ctxK >> c & 1) kt++; else posX[c] = j; }
    int posK[16]; kt = 0; for (int j = 0; j < HS; j++) if (ctxK >> hidx[j] & 1) posK[kt++] = j;
    int KS = 1 << ctxKn; for (int v = 0; v < KS; v++){ int l = 0; for (int t = 0; t < ctxKn; t++) if (v >> t & 1) l |= 1 << posK[t]; mapT[v] = l; }
    int S = 1 << HS; uint64_t T1 = mach_absolute_time();
    for (int k = 0; k < S; k++){ for (int j = 0; j < 6; j++) F[k][j] = 0; for (int m = 0; m < 6; m++) U[m][k] = 0; }
    uint64_t T2 = mach_absolute_time();
    for (int v = 0; v < KS; v++){ int l = mapT[v]; for (int j = 0; j < 6; j++) F[l][j] = ctxFb[v][j]; for (int m = 0; m < 6; m++) U[m][l] = mapT[ctxUb[m][v]]; }
    uint64_t T3 = mach_absolute_time();
    for (u64 xs = X; xs; xs &= xs - 1){ int x = __builtin_ctzll(xs); u64 lower = X & ((1ULL << x) - 1);
        for (int q = 0; q < ctxListN[x]; q++){ int i = ctxList[x][q]; u64 rest = ctxErest[i];
            if (rest & lower) continue;                         // handled at its lowest drawn card
            u64 nx = rest & X; int jn = ctxEj0[i] - pc(nx);
            if (jn == 0) return 1;
            int l = mapT[ctxEkl[i]]; for (u64 t = nx; t; t &= t - 1) l |= 1 << posX[__builtin_ctzll(t)];
            F[mapT[ctxEkl[i]]][ctxEj0[i]] -= 1; F[l][jn] += 1; for (int m = jn; m < 6; m++) U[m][l] |= l; } }
    uint64_t T4 = mach_absolute_time();
    for (int b = 0; b < HS; b++) for (int k = 0; k < S; k++) if (k >> b & 1){
        for (int j = 0; j < 6; j++) F[k][j] += F[k ^ (1 << b)][j];
        for (int m = 0; m < 6; m++) U[m][k] |= U[m][k ^ (1 << b)]; }
    uint64_t T5 = mach_absolute_time();
    ph_t[0] += T1 - T0; ph_t[1] += T2 - T1; ph_t[2] += T3 - T2; ph_t[3] += T4 - T3; ph_t[4] += T5 - T4; ph_n++;
    nrel = -1;                                                  // rel lists not built (P_dfs unusable here)
    return 0;
}
static int set_state(u64 H, u64 R){          // returns 1 if H already wins
    Hm = H; Rm = R; Ncur = pc(R); HS = 0;
    for (int c = 0; c < 64; c++) if (H >> c & 1) hidx[HS++] = c;
    if (ENUM_ON && DFS_MAX_M == 0 && (H & ctxK) == ctxK && (H | R) == ctxKR) return set_state_inc(H);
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
    static u64 A[20000]; int na = 0;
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

static int DFS_MAX_M = 3;
static double P_ie(u64 K, int m);
static int USE_IE = 1;
static double P_exact(u64 K, int m){ return m <= DFS_MAX_M ? P_dfs(K, m) : (USE_IE ? P_ie(K, m) : P_dp(K, m)); }
long long catub_calls = 0, cat_hits = 0, cat_miss = 0;
// Global memo for category probabilities. Each key holds everything the value depends on:
//   suit s : (kept cards of s, deck cards of s, m, #other deck cards)  - suit index itself is irrelevant
//   ranks  : per rank (#kept, #in deck), m
//   straight: per rank (kept?, #in deck), m
#define CCAP (1 << 21)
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
static double catP(u64 K, int m, int which){          // which 0-3 suit, 4 ranks, 5 straights, 6 ranks|straights
    if (!ckey){ ckey = malloc(CCAP * sizeof(u128)); cval = malloc(CCAP * sizeof(double)); cused = calloc(CCAP, 1); }
    // per-(K, deck) profiles, recomputed only when K or the deck changes (P_ie / catUB call catP repeatedly)
    static u64 lK = ~0ULL, lR = ~0ULL; static u128 profC, profS; static u64 skm[4], srm[4]; static int snr[4];
    if (K != lK || Rm != lR){ lK = K; lR = Rm; profC = profS = 0;
        for (int s2 = 0; s2 < 4; s2++){ skm[s2] = srm[s2] = 0; snr[s2] = 0; }
        for (int r = 2; r <= 14; r++){ int kc = 0, rc = 0;
            for (int s2 = 0; s2 < 4; s2++){ int t = byRS[r][s2]; if (t < 0) continue;
                if (K >> t & 1){ kc++; skm[s2] |= 1ULL << (r-2); } else if (Rm >> t & 1){ rc++; srm[s2] |= 1ULL << (r-2); snr[s2]++; } }
            profC |= (u128)(kc | rc << 3) << (6 * (r - 2)); profS |= (u128)((kc > 0) | rc << 3) << (6 * (r - 2)); } }
    u128 key = (u128)(which < 4 ? 0 : which) | ((u128)m << 4) | ((u128)RULE << 8);
    if (which >= 8){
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
    cat_miss++; cp_miss[wb]++;
    static FILE *dumpf = NULL; static int dumpinit = 0;
    if (!dumpinit){ dumpinit = 1; if (getenv("DUMP8")) dumpf = fopen(getenv("DUMP8"), "w"); } long long s0 = dp_states; double t0 = CATPROF ? now() : 0;
    int save = CAT; CAT = which >= 8 ? ((1 << (which - 8)) | 0x30) : which == 6 ? 0x30 : 1 << which; v = USE_DP1 ? P_dp1(K, m) : P_dp(K, m); CAT = save;
    if (CATPROF) cp_time[wb] += now() - t0; cp_states[wb] += dp_states - s0;
    if (dumpf && which >= 8){ int sx = which - 8; fprintf(dumpf, "%d %llu %llu", m, (unsigned long long)skm[sx], (unsigned long long)srm[sx]);
        for (int r = 0; r < 13; r++) fprintf(dumpf, " %d", (int)((profC >> (6*r)) & 63));
        fprintf(dumpf, " %.17g %lld\n", v, dp_states - s0); }
    cache_put(key, v); return v;
}
// Exact P via disjoint flushes (hand <= 9 cards: two suits can't both hold 5):
//   P(win) = P(U) + sum_s [ P(F_s or U) - P(U) ],  U = rank hands or straights.
static double P_ie(u64 K, int m){
    if (pc(K) + m >= 10){ int sv = CAT; CAT = 0x3f; double v = P_dp(K, m); CAT = sv; return v; }
    double pu = catP(K, m, 6), t = pu;              // P(U), cached by rank profile
    for (int s2 = 0; s2 < 4; s2++){
        int ks = 0, rsu = 0; for (int r = 2; r <= 14; r++){ int q = byRS[r][s2]; if (q < 0) continue; if (K >> q & 1) ks++; else if (Rm >> q & 1) rsu++; }
        if (ks + (m < rsu ? m : rsu) < 5) continue;
        double pf = catP(K, m, s2); if (pf == 0) continue;
        double pfu = catP(K, m, 8 + s2);                                        // P(F_s or U), cached
        t += pfu - pu;
    }
    return t;
}
// Exact upper bound: P(win) <= sum over categories of P(win in that category).
static double catUB(u64 K, int m, double stop){
    double t = 0; catub_calls++;
    for (int i = 0; i < 6; i++){
        if (i < 4){      // suit can't reach 5 cards -> 0
            int ks = 0, rsu = 0; for (int r = 2; r <= 14; r++){ int q = byRS[r][i]; if (q < 0) continue; if (K >> q & 1) ks++; else if (Rm >> q & 1) rsu++; }
            if (ks + (m < rsu ? m : rsu) < 5) continue;
        }
        if (i == 5 && RULE == 0 && NT == 40) continue;   // Abandoned: no straight wins
        t += catP(K, m, i);
        if (t > stop) break;
    }
    return t;
}

// ======================================================================= V1
typedef struct { u64 K; int m; double ub; } Cand;
static int cmp_cand(const void *a, const void *b){ double x = ((Cand*)a)->ub, y = ((Cand*)b)->ub; return x < y ? 1 : x > y ? -1 : 0; }

long long v1_calls = 0, v1_evals = 0;
static int TOPK = 0;
static int USE_CATUB = 1;                          // 0 = exact; k>0 = evaluate only the k best-bounded keeps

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
        cs[nc].K = K; cs[nc].m = m; cs[nc].ub = ub; nc++;
    }
    // max-heap on ub: O(n) build, pop only as many keeps as the loop visits
    for (int i = nc / 2 - 1; i >= 0; i--){ int j = i; Cand x = cs[j];
        while (1){ int c = 2 * j + 1; if (c >= nc) break; if (c + 1 < nc && cs[c+1].ub > cs[c].ub) c++; if (cs[c].ub <= x.ub) break; cs[j] = cs[c]; j = c; }
        cs[j] = x; }
    double best = 0; u64 bk = 0; int hn = nc; Cand popped;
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

// ======================================================================= Vd (any number of discards)
static u64 rs = 0x9E3779B97F4A7C15ULL;
static u64 xr(void){ rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static u64 mix(u64 x){ x += 0x9E3779B97F4A7C15ULL; x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL; x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL; return x ^ (x >> 31); }

static int SAMPLES[8];                         // per depth d: 0 = exact enumeration
static int SHORTLIST[8];                       // per depth d: 0 = all actions (bound-pruned)
static double SLACK = 0.0;                     // sampled cut: drop actions with UB < best_est - slack

static double Vd(u64 H, u64 R, int d, u64 seed, u64 *bestK);

static double chance(u64 K, u64 R, int m, int d, u64 seed){
    // E_X V_{d-1}(K u X, R \ X)
    int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
    int ns = SAMPLES[d];
    double tot = 0;
    if (ns == 0 || binom(n, m) <= ns){                 // exact enumeration
        int idx[8]; for (int i = 0; i < m; i++) idx[i] = i;
        double cnt = 0;
        while (1){
            u64 X = 0; for (int i = 0; i < m; i++) X |= 1ULL << cards[idx[i]];
            tot += d - 1 == 1 ? V1(K | X, R & ~X, NULL) : Vd(K | X, R & ~X, d - 1, mix(seed ^ X), NULL);
            cnt++;
            int i = m - 1; while (i >= 0 && idx[i] == n - m + i) i--;
            if (i < 0) break;
            idx[i]++; for (int j = i + 1; j < m; j++) idx[j] = idx[j-1] + 1;
        }
        return tot / cnt;
    }
    for (int s = 0; s < ns; s++){                      // common random numbers: sample s uses the
        u64 st = mix(seed + 0x1000 * (u64)s);          // same deck order for every action
        int a[64]; memcpy(a, cards, n * sizeof(int));
        u64 X = 0;
        for (int i = 0; i < m; i++){ st = mix(st); int j = i + (int)(st % (u64)(n - i)); int t = a[i]; a[i] = a[j]; a[j] = t; X |= 1ULL << a[i]; }
        tot += d - 1 == 1 ? V1(K | X, R & ~X, NULL) : Vd(K | X, R & ~X, d - 1, mix(st), NULL);
    }
    return tot / ns;
}

long long vd_actions = 0;
static double Vd(u64 H, u64 R, int d, u64 seed, u64 *bestK){
    if (d == 1) return V1(H, R, bestK);
    for (int i = 0; i < NE; i++) if ((E[i] & ~H) == 0) return 1.0;
    int hs = pc(H), hi[16], n = 0; for (int c = 0; c < 64; c++) if (H >> c & 1) hi[n++] = c;
    static Cand csd[8][1024]; Cand *cs = csd[d]; int nc = 0;
    u64 saveR = Rm; int saveN = Ncur;
    Rm = R; Ncur = pc(R);
    for (int kl = 0; kl < (1 << hs) - 1; kl++){
        int k = __builtin_popcount(kl); if (k < hs - 5) continue;
        u64 K = 0; for (int j = 0; j < hs; j++) if (kl >> j & 1) K |= 1ULL << hi[j];
        int m = hs - k;
        double ub = P_dp(K, m + 5 * (d - 1));          // clairvoyant bound: final hand within K + next m+5(d-1) cards
        if (ub <= 0) continue;
        cs[nc].K = K; cs[nc].m = m; cs[nc].ub = ub; nc++;
    }
    Rm = saveR; Ncur = saveN;
    qsort(cs, nc, sizeof(Cand), cmp_cand);
    double best = 0; u64 bk = 0;
    int exact = SAMPLES[d] == 0;
    for (int i = 0; i < nc; i++){
        if (SHORTLIST[d] && i >= SHORTLIST[d]) break;
        if (cs[i].ub <= best - (exact ? 0 : SLACK)) break;
        vd_actions++;
        double v = chance(cs[i].K, R, cs[i].m, d, seed);
        if (v > best){ best = v; bk = cs[i].K; }
    }
    if (bestK) *bestK = bk;
    return best;
}


// ======================================================================= racing solver (any d)
// Shortlist actions by a cheap proxy P_dp(K, m + PROXY_EXTRA), then successive halving with
// common random numbers: every action is scored on the same deck orders, and an action is
// dropped once its paired mean difference to the leader is below -Z standard errors.
typedef struct { int shortlist, n0, nmax, proxy_extra; double z; int v1topk; } RaceCfg;
static RaceCfg RC[8];
static int COND = 0;                            // conditional sampling (needs proxy_extra == 0)                           // per depth
long long race_v1 = 0;

static double race(u64 H, u64 R, int d, u64 seed, u64 *bestK, int *nused);

static double sample_value(u64 K, u64 R, int m, int d, u64 seed, int s){
    int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
    u64 st = mix(seed + 0x1000 * (u64)s); u64 X;
    while (1){                                   // COND: sample only draws that do not win at once
        X = 0;                                   // (their exact probability p0 is added back by the caller)
        for (int i = 0; i < m; i++){ st = mix(st); int j = i + (int)(st % (u64)(n - i)); int t = cards[i]; cards[i] = cards[j]; cards[j] = t; X |= 1ULL << cards[i]; }
        if (!COND) break;
        int w = 0; u64 HX = K | X; for (int i = 0; i < NE; i++) if ((E[i] & ~HX) == 0){ w = 1; break; }
        if (!w) break;
    }
    if (d - 1 == 1){ int save = TOPK; TOPK = RC[1].v1topk; race_v1++; double v = V1(K | X, R & ~X, NULL); TOPK = save; return v; }
    return race(K | X, R & ~X, d - 1, mix(st), NULL, NULL);
}

static double race(u64 H, u64 R, int d, u64 seed, u64 *bestK, int *nused){
    if (d == 1){ int save = TOPK; TOPK = RC[1].v1topk; double v = V1(H, R, bestK); TOPK = save; return v; }
    for (int i = 0; i < NE; i++) if ((E[i] & ~H) == 0) return 1.0;
    RaceCfg c = RC[d];
    int hs = pc(H), hi[16], n = 0; for (int q = 0; q < 64; q++) if (H >> q & 1) hi[n++] = q;
    Cand cs[1024]; int nc = 0;
    u64 saveR = Rm; int saveN = Ncur; Rm = R; Ncur = pc(R);
    for (int kl = 0; kl < (1 << hs) - 1; kl++){
        int k = __builtin_popcount(kl); if (k < hs - 5) continue;
        u64 K = 0; for (int j = 0; j < hs; j++) if (kl >> j & 1) K |= 1ULL << hi[j];
        int m = hs - k; cs[nc].K = K; cs[nc].m = m;
        cs[nc].ub = P_dp(K, m + c.proxy_extra); nc++;          // proxy: P(win right after this draw [+extra])
    }
    Rm = saveR; Ncur = saveN;
    qsort(cs, nc, sizeof(Cand), cmp_cand);
    int A = c.shortlist && c.shortlist < nc ? c.shortlist : nc;
    if (A == 1){ if (bestK) *bestK = cs[0].K; double t = 0; for (int s = 0; s < c.n0; s++) t += sample_value(cs[0].K, R, cs[0].m, d, seed, s);
        t /= c.n0; return COND ? cs[0].ub + (1 - cs[0].ub) * t : t; }
    double *val = calloc((size_t)A * c.nmax, sizeof(double)); int alive[1024], na = A, done = 0, nn = c.n0;
    for (int a = 0; a < A; a++) alive[a] = 1;
    int lead = 0;
    while (1){
        for (int a = 0; a < A; a++) if (alive[a]) for (int s = done; s < nn; s++){
            double v = sample_value(cs[a].K, R, cs[a].m, d, seed, s);
            if (COND) v = cs[a].ub + (1 - cs[a].ub) * v;          // unbiased: E = p0 + (1-p0) E[V | no win]
            val[a * c.nmax + s] = v; }
        done = nn;
        double bm = -1; for (int a = 0; a < A; a++) if (alive[a]){ double t = 0; for (int s = 0; s < done; s++) t += val[a*c.nmax+s]; t /= done; if (t > bm){ bm = t; lead = a; } }
        for (int a = 0; a < A; a++) if (alive[a] && a != lead){
            double mu = 0, sq = 0; for (int s = 0; s < done; s++){ double x = val[a*c.nmax+s] - val[lead*c.nmax+s]; mu += x; sq += x*x; }
            mu /= done; double var = sq / done - mu * mu; if (var < 1e-12) var = 1e-12;
            if (mu + c.z * sqrt(var / done) < 0){ alive[a] = 0; na--; }
        }
        if (na == 1 || done >= c.nmax) break;
        nn = done * 2 > c.nmax ? c.nmax : done * 2;
    }
    if (getenv("RACE_DUMP") && bestK) for (int a = 0; a < A; a++){       // top level only
        int ns = alive[a] ? done : 0; double t = 0; for (int s = 0; s < done; s++) t += val[a*c.nmax+s];
        printf("#cand %lu %lu %d %.6f %d\n", H, cs[a].K, cs[a].m, t / done, alive[a]); (void)ns; }
    double t = 0; for (int s = 0; s < done; s++) t += val[lead*c.nmax+s];
    free(val);
    if (bestK) *bestK = cs[lead].K; if (nused) *nused = done;
    return t / done;
}



// ======================================================================= category-split action bound
// V(K) = E_X max_K' P(K' u Y wins) <= sum_g E_X max_K' P_g(K' u Y wins), g = each suit's flush
// (incl. straight flush) and U = rank hands or straights. For a suit only that suit's drawn cards
// matter (others are a count); for U only the per-rank counts matter. No look-ahead is granted,
// so this is far tighter than the clairvoyant bound, and exact (never below the true value).
static double ub_suit(u64 K, u64 R, int m, int s, int hs){
    int N = pc(R); u64 Rs = 0, Ks = 0; u64 others[64]; int no = 0;
    for (int r = 2; r <= 14; r++){ int t = byRS[r][s]; if (t < 0) continue; if (R >> t & 1) Rs |= 1ULL << t; if (K >> t & 1) Ks |= 1ULL << t; }
    for (int c = 0; c < 64; c++) if ((R >> c & 1) && !(Rs >> c & 1)) others[no++] = c;
    int sc[16], ns = 0; for (int c = 0; c < 64; c++) if (Rs >> c & 1) sc[ns++] = c;
    double tot = 0;
    u64 saveR = Rm; int saveN = Ncur;
    for (int xm = 0; xm < (1 << ns); xm++){
        int j = __builtin_popcount(xm); if (j > m) continue;
        double w = binom(no, m - j); if (w == 0) continue;
        u64 Xs = 0; for (int i = 0; i < ns; i++) if (xm >> i & 1) Xs |= 1ULL << sc[i];
        u64 T0 = Ks | Xs;                         // suit-s cards in the new hand
        u64 deck = (R & ~Xs); for (int i = 0; i < m - j; i++) deck &= ~(1ULL << others[i]);   // any m-j other cards leave
        Rm = deck; Ncur = pc(deck);
        double best = 0; int t0n = pc(T0);
        int tc[16], nt = 0; for (int c = 0; c < 64; c++) if (T0 >> c & 1) tc[nt++] = c;
        for (int tm = 0; tm < (1 << nt); tm++){   // keep any subset of the suited cards (padding keeps are blanks)
            int k = __builtin_popcount(tm); if (k > hs - 1) continue;
            u64 T = 0; for (int i = 0; i < nt; i++) if (tm >> i & 1) T |= 1ULL << tc[i];
            int mm = hs - (k < hs - 5 ? hs - 5 : k);
            double p = catP(T, mm, s); if (p > best) best = p;
            if (best >= 1) break;
        }
        (void)t0n;
        tot += w * best;
    }
    Rm = saveR; Ncur = saveN;
    return tot / binom(N, m);
}

static int hcnt[15], dcnt[15], xv[15];
static double ubU_tot; static int ubU_m, ubU_hs;
static double ubU_eval(void){            // max over keep-count vectors of P(U)
    // build representative masks: per rank, hand cards use suits [0,h), deck cards next d suits
    int h[15], d[15]; for (int r = 2; r <= 14; r++){ h[r] = hcnt[r] + xv[r]; d[r] = dcnt[r] - xv[r]; }
    u64 deck = 0; for (int r = 2; r <= 14; r++) for (int q = h[r]; q < h[r] + d[r]; q++) deck |= 1ULL << byRS[r][q];
    u64 saveR = Rm; int saveN = Ncur; Rm = deck; Ncur = pc(deck);
    int rk[15], nr = 0; for (int r = 2; r <= 14; r++) if (h[r]) rk[nr++] = r;
    int t[15] = {0}; double best = 0;
    while (1){
        int k = 0; u64 K = 0; for (int i = 0; i < nr; i++){ int r = rk[i]; k += t[r]; for (int q = 0; q < t[r]; q++) K |= 1ULL << byRS[r][q]; }
        if (k <= ubU_hs - 1){ int mm = ubU_hs - (k < ubU_hs - 5 ? ubU_hs - 5 : k); double p = catP(K, mm, 6); if (p > best) best = p; }
        if (best >= 1) break;
        int i = 0; while (i < nr){ int r = rk[i]; if (t[r] < h[r]){ t[r]++; break; } t[r] = 0; i++; }
        if (i == nr) break;
    }
    Rm = saveR; Ncur = saveN;
    return best;
}
static void ubU_rec(int r, int left, double w){
    if (r > 14){ if (left == 0) ubU_tot += w * ubU_eval(); return; }
    for (int x = 0; x <= dcnt[r] && x <= left; x++){ xv[r] = x; ubU_rec(r + 1, left - x, w * binom(dcnt[r], x)); }
    xv[r] = 0;
}
static double ub_U(u64 K, u64 R, int m, int hs){
    for (int r = 2; r <= 14; r++){ hcnt[r] = dcnt[r] = 0; for (int q = 0; q < 4; q++){ int t = byRS[r][q]; if (t < 0) continue; if (K >> t & 1) hcnt[r]++; else if (R >> t & 1) dcnt[r]++; } }
    ubU_tot = 0; ubU_m = m; ubU_hs = hs; ubU_rec(2, m, 1.0);
    return ubU_tot / binom(pc(R), m);
}
static double action_ub(u64 K, u64 R, int m, int hs, double stop){
    double t = ub_U(K, R, m, hs); if (t > stop) return t;
    for (int s = 0; s < 4; s++){ t += ub_suit(K, R, m, s, hs); if (t > stop) return t; }
    return t;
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

long long ex_v1 = 0, ex_orbits = 0;
// exact E_X V1(K u X, R \ X); stab = automorphisms fixing H and K
static int NWORK = 1;                           // worker processes for exact_chance (env THREADS)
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
    if (getenv("PROGRESS") && wk == 0) fprintf(stderr, "   enumerating %.0f draws, |Stab| = %d\n", total, ns);
    while (1){
        long long blk = it++ >> 8;
        if (getenv("PROGRESS") && wk == 0 && it % 200000 == 0) fprintf(stderr, "     %lld/%.0f draws, %.0fs, orbits %lld\n", it, total, now() - t0, ex_orbits);
        if (blk % nw != wk) goto next;
        u64 X = 0; for (int i = 0; i < m; i++) X |= 1ULL << cards[idx[i]];
        int canon = 1, fix = 0;
        for (int q = 0; q < ns; q++){ u64 y = gimg(stab[q], X); if (y < X){ canon = 0; break; } if (y == X) fix++; }
        if (canon){
            double w = (double)ns / fix;              // orbit size = |Stab| / |Stab_X|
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

// ---- delta-certified pruning (env CERT=delta): sample draws conditional on no immediate win,
// empirical-Bernstein (Maurer-Pontil) upper bound on E[V1 | no win], V <= p0 + (1-p0)*UCB.
static double CERT_DELTA = 0; static int cert_pruned = 0; static long long cert_samples = 0;
static void cert_part(u64 K, u64 R, int m, u64 seed, long long i0, long long i1, int wk, int nw, double out[2]){
    int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
    u64 *sub = malloc(NE * sizeof(u64)); int ns2 = 0; for (int i = 0; i < NE; i++) if (!(E[i] & ~(K | R))) sub[ns2++] = E[i];
    u64 *saveEL = EL; int saveNEL = NEL; EL = sub; NEL = ns2;
    double s = 0, s2 = 0;
    for (long long i = i0; i < i1; i++){ if (i % nw != wk) continue;
        u64 st = mix(seed ^ (0x51ED27ULL * (u64)(i + 1))), X;
        while (1){                                   // rejection: uniform over draws with no immediate win
            int p[64]; memcpy(p, cards, n * sizeof(int)); X = 0;
            for (int j = 0; j < m; j++){ st = mix(st); int r = j + (int)(st % (u64)(n - j)); int t = p[j]; p[j] = p[r]; p[r] = t; X |= 1ULL << p[j]; }
            u64 KX = K | X; int win = 0; for (int e = 0; e < ns2; e++) if (!(sub[e] & ~KX)){ win = 1; break; }
            if (!win) break; }
        double v = V1(K | X, R & ~X, NULL); s += v; s2 += v * v; }
    EL = saveEL; NEL = saveNEL; free(sub); out[0] = s; out[1] = s2;
}
static void cert_batch(u64 K, u64 R, int m, u64 seed, long long i0, long long i1, double acc[2]){
    if (NWORK <= 1){ double o[2]; cert_part(K, R, m, seed, i0, i1, 0, 1, o); acc[0] += o[0]; acc[1] += o[1]; return; }
    int fds[64][2]; pid_t pids[64]; fflush(stdout); fflush(stderr);
    for (int w = 0; w < NWORK; w++){ if (pipe(fds[w])) exit(4); pid_t p = fork(); if (p < 0) exit(4);
        if (p == 0){ close(fds[w][0]); double o[2]; cert_part(K, R, m, seed, i0, i1, w, NWORK, o); if (write(fds[w][1], o, sizeof o) != sizeof o) _exit(5); _exit(0); }
        pids[w] = p; close(fds[w][1]); }
    for (int w = 0; w < NWORK; w++){ double o[2]; ssize_t got = 0;
        while (got < (ssize_t)sizeof o){ ssize_t r = read(fds[w][0], (char*)o + got, sizeof o - got); if (r <= 0){ fprintf(stderr, "cert worker failed\n"); exit(4); } got += r; }
        close(fds[w][0]); int st; waitpid(pids[w], &st, 0); acc[0] += o[0]; acc[1] += o[1]; }
}
// returns 1 if certified V(K) < best with failure prob <= CERT_DELTA (union over the looks)
static int cert_prune(u64 K, u64 R, int m, double p0, double best, double *ucb_out){
    const int LOOKS = 4; const long long NS[4] = {512, 2048, 8192, 32768};
    double lg = log(2.0 * LOOKS / CERT_DELTA), acc[2] = {0, 0}; long long done = 0;
    for (int L = 0; L < LOOKS; L++){
        cert_batch(K, R, m, 0xC0FFEEULL ^ K, done, NS[L], acc); cert_samples += NS[L] - done; done = NS[L];
        double n = done, mu = acc[0] / n, var = (acc[1] - n * mu * mu) / (n - 1); if (var < 0) var = 0;
        double ucb = mu + sqrt(2 * var * lg / n) + 7 * lg / (3 * (n - 1)); if (ucb > 1) ucb = 1;
        double vub = p0 + (1 - p0) * ucb; *ucb_out = vub;
        if (vub < best) return 1;
        double est = p0 + (1 - p0) * mu;
        if (est > best - 0.002) return 0;            // near-tie: stop sampling, solve exhaustively
    }
    return 0;
}

// ---- CERT pipeline, parallel over actions: worker pool pulls actions from a shared counter and runs
// catUB(m+5) -> see-ahead P_dp(m+5) -> sequential certification, single-threaded per action.
typedef struct { int status; double ub, est, s, s2, logcap; long long n; } ActRes;
static int CERT_BET; static void cert_bet(u64 K, u64 R, int m, double p0, double best, ActRes *r);
static const long long CNS[4] = {512, 2048, 8192, 32768};
// one look of the certification; returns 1 if decided (pruned, or near-tie -> stop sampling)
static int cert_look(double p0, double best, ActRes *r){
    double lg = log(2.0 * 4 / CERT_DELTA);
    double n = r->n, mu = r->s / n, var = (r->s2 - n * mu * mu) / (n - 1); if (var < 0) var = 0;
    double ucb = mu + sqrt(2 * var * lg / n) + 7 * lg / (3 * (n - 1)); if (ucb > 1) ucb = 1;
    double vub = p0 + (1 - p0) * ucb; if (vub < r->ub) r->ub = vub;
    r->est = p0 + (1 - p0) * mu;
    if (vub < best){ r->status = 3; return 1; }
    return r->est > best - 0.002;
}     // status 1 cat, 2 see-ahead, 3 cert-pruned, 0 survivor
static void act_screen(u64 K, u64 R, int m, double p0, double best, ActRes *r){
    Rm = R; Ncur = pc(R); r->ub = 1; r->est = p0;
    if (catUB(K, m + 5, best) <= best){ r->status = 1; return; }
    if (!getenv("NOSEE")){
        Rm = R; Ncur = pc(R);
        double ub = P_dp(K, m + 5); r->ub = ub;
        if (ub <= best){ r->status = 2; return; } }
    if (CERT_BET){ cert_bet(K, R, m, p0, best, r); return; }
    // looks 0-1 here (single core); looks 2-3 later with draws split over all workers
    r->s = r->s2 = 0; r->n = 0; r->status = 0;
    int sv = DFS_MAX_M; DFS_MAX_M = 3;
    for (int L = 0; L < 2; L++){
        double o[2]; cert_part(K, R, m, 0xC0FFEEULL ^ K, r->n, CNS[L], 0, 1, o);
        cert_samples += CNS[L] - r->n; r->s += o[0]; r->s2 += o[1]; r->n = CNS[L];
        if (cert_look(p0, best, r)){ if (r->status != 3) r->n = -r->n; break; }   // n < 0: near-tie, no more looks
    }
    DFS_MAX_M = sv;
}
// Betting test (Waudby-Smith & Ramdas): H0: E[V1 | no immediate win] >= thr. Capital prod(1 + lam_i (thr - x_i)),
// lam_i predictable in [0, 0.5/(1-thr)]: nonnegative supermartingale under H0, so by Ville stopping at
// capital >= 1/delta errs with prob <= delta at any stopping time. Same draw stream as cert_part.
static int CERT_BET = 1; static long long BET_MAXN = 1024;
static void cert_bet(u64 K, u64 R, int m, double p0, double best, ActRes *r){
    r->s = r->s2 = 0; r->n = 0; r->status = 0; r->ub = 1; r->est = p0;
    double thr = (best - p0) / (1 - p0);
    if (thr >= 1){ r->status = 0; return; }
    if (thr <= 0){ r->status = 0; return; }                  // cannot be beaten by sampling alone
    int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
    u64 *sub = malloc(NE * sizeof(u64)); int ns2 = 0; for (int i = 0; i < NE; i++) if (!(E[i] & ~(K | R))) sub[ns2++] = E[i];
    u64 *saveEL = EL; int saveNEL = NEL; EL = sub; NEL = ns2;
    int sv = DFS_MAX_M; DFS_MAX_M = 3;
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
    DFS_MAX_M = sv; EL = saveEL; NEL = saveNEL; free(sub);
}
// values x_i (conditional draws, same stream as cert_bet) for i in [i0, i1), computed by all workers
static void bet_values(u64 K, u64 R, int m, long long i0, long long i1, double *out){
    long long nn = i1 - i0; double *sh = mmap(NULL, nn * sizeof(double), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    pid_t pids[64]; int nw = NWORK; fflush(stdout); fflush(stderr);
    for (int w = 0; w < nw; w++){ pid_t p = fork(); if (p < 0) exit(4);
        if (p == 0){
            int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
            u64 *sub = malloc(NE * sizeof(u64)); int ns2 = 0; for (int i = 0; i < NE; i++) if (!(E[i] & ~(K | R))) sub[ns2++] = E[i];
            EL = sub; NEL = ns2; DFS_MAX_M = 3; u64 seed = 0xC0FFEEULL ^ K;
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
static void cert_deep(u64 K, u64 R, int m, double p0, double best, ActRes *r){
    if (r->n < 0){ r->n = -r->n; return; }
    int sv = DFS_MAX_M; DFS_MAX_M = 3;
    for (int L = 2; L < 4; L++){
        double acc[2] = {0, 0}; cert_batch(K, R, m, 0xC0FFEEULL ^ K, r->n, CNS[L], acc);
        cert_samples += CNS[L] - r->n; r->s += acc[0]; r->s2 += acc[1]; r->n = CNS[L];
        if (cert_look(p0, best, r)) break;
    }
    DFS_MAX_M = sv;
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
    for (int i = 0; i < nc; i++){ int dup = 0;
        for (int q = 0; q < nsh && !dup; q++){ u64 y = gimg(stabH[q], cs[i].K); if (y != cs[i].K) for (int j = 0; j < na; j++) if (a[j].K == y){ dup = 1; break; } }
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
            double t1 = now(); int ndeep = 0, nfin = 0;
            for (int j = 0; j < np; j++) if (!pr[j].status && CERT_BET && pr[j].n > 0){ ndeep++; bet_deep(pend[j].K, R, pend[j].m, pend[j].ub, best, &pr[j]); }
            for (int j = 0; j < np; j++) if (!pr[j].status && !CERT_BET){ ndeep++; if (pr[j].n > 0) nfin++; cert_deep(pend[j].K, R, pend[j].m, pend[j].ub, best, &pr[j]); }
            if (verbose) fprintf(stderr, "   phase1 %.2fs, deep %d actions (%d sampled further) %.2fs\n", t1 - t0, ndeep, nfin, now() - t1);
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

static double exact2(u64 H, u64 *bestK, int *n_exact, int *n_pruned_cat, int *n_pruned_full, int verbose){
    if (CERT_DELTA > 0 && !getenv("CERT_OLD")) return exact2_cert(H, bestK, n_exact, n_pruned_cat, n_pruned_full, verbose);
    u64 R = ((1ULL << NT) - 1) & ~H;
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
        int dup = 0; for (int q = 0; q < nsh && !dup; q++){ u64 y = gimg(stabH[q], K); if (y != K) for (int j = 0; j < i; j++) if (cs[j].K == y){ dup = 1; break; } }
        if (dup) continue;
        if (best >= 0){
            Rm = R; Ncur = pc(R);
            double cub = catUB(K, m + 5, best);          // clairvoyant bound, split by category (cheap)
            if (cub <= best){ (*n_pruned_cat)++; continue; }
            Rm = R; Ncur = pc(R);
            double ub = P_dp(K, m + 5);                  // clairvoyant bound (exact DP)
            if (ub <= best){ (*n_pruned_full)++; continue; }
            if (CERT_DELTA > 0){ double t0 = now(), vub;
                if (cert_prune(K, R, m, cs[i].ub, best, &vub)){ cert_pruned++;
                    if (verbose) fprintf(stderr, "   K %llu keep %2d cards  p0 %.4f  CERT-pruned  ub %.6f  (%.1fs)\n", (unsigned long long)K, 8 - m, cs[i].ub, vub, now() - t0);
                    continue; } }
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
    if (argc < 3){ fprintf(stderr, "usage: v2 problem.prob mode ...\n"); return 1; }
    load(argv[1]); const char *mode = argv[2];
    if (getenv("CERT_EB")) CERT_BET = 0;
    if (getenv("CATPROF")) CATPROF = 1;
    if (getenv("NODP1")) USE_DP1 = 0;
    if (getenv("MAXABS")) MAXABS = 1;
    if (getenv("BET_MAXN")) BET_MAXN = atoll(getenv("BET_MAXN"));
    if (getenv("CERT")) CERT_DELTA = atof(getenv("CERT"));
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
            if (fabs(a - b) > 1e-12){ printf("MISMATCH m=%d dp=%.12f dfs=%.12f H=%lu K=%lu R=%lu\n", m, a, b, H, K, R); return 1; }
            done++;
        }
        printf("validate: %d keeps, max |dp-dfs| = %.2e\n", n, md);
    } else if (!strcmp(mode, "finddiff")){             // K R m: list draws where DP disagrees with edge containment
        u64 K = strtoull(argv[3],0,10), R = strtoull(argv[4],0,10); int m = atoi(argv[5]);
        int cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
        int idx[8]; for (int i = 0; i < m; i++) idx[i] = i; int shown = 0;
        while (1){
            u64 Y = 0; for (int i = 0; i < m; i++) Y |= 1ULL << cards[idx[i]];
            int truth = 0; for (int i = 0; i < NE; i++) if ((E[i] & ~(K|Y)) == 0){ truth = 1; break; }
            Rm = Y; Ncur = m; int dp = P_dp(K, m) > 0.5;
            if (dp != truth && shown++ < 10){ printf("truth %d dp %d :", truth, dp);
                for (int c = 0; c < 64; c++) if ((K|Y) >> c & 1) printf(" %d%c", trank[c], "SHCD"[tsuit[c]]); printf("\n"); }
            int i = m - 1; while (i >= 0 && idx[i] == n - m + i) i--; if (i < 0) break;
            idx[i]++; for (int j = i + 1; j < m; j++) idx[j] = idx[j-1] + 1;
        }
        printf("%d disagreements\n", shown);
    } else if (!strcmp(mode, "query")){                // "H R" lines -> exact V1
        if (argc > 3) TOPK = atoi(argv[3]);
        if (getenv("NOCAT")) USE_CATUB = 0;
        u64 H, R, K; while (scanf("%lu %lu", &H, &R) == 2){ double v = V1(H, R, &K); printf("%.12f %lu\n", v, K); }
    } else if (!strcmp(mode, "time_ub")){              // cost and value of the clairvoyant bound P_dp(K, m+extra)
        int n = atoi(argv[3]), extra = atoi(argv[4]);
        for (int t = 0; t < n; t++){
            u64 H, R; random_state(8, 0, &H, &R); Rm = R; Ncur = pc(R);
            for (int m = 1; m <= 5; m++){
                u64 K = 0; int k = 0; for (int c = 0; c < 64 && k < 8 - m; c++) if (H >> c & 1){ K |= 1ULL << c; k++; }
                long long s0 = dp_states; double t0 = now(); double v = P_dp(K, m + extra);
                printf("m=%d+%d  ub=%.4f  %.1f ms  %lld states\n", m, extra, v, 1000*(now()-t0), dp_states - s0);
            }
        }
    } else if (!strcmp(mode, "actions")){              // every keep of an opening at d=2: proxies + sampled value
        int ns = atoi(argv[3]); TOPK = atoi(argv[4]); SAMPLES[2] = ns;
        u64 H;
        while (scanf("%lu", &H) == 1){
            u64 R = ((1ULL << NT) - 1) & ~H;
            int hi[16], n = 0; for (int c = 0; c < 64; c++) if (H >> c & 1) hi[n++] = c;
            for (int kl = 0; kl < 255; kl++){
                int k = __builtin_popcount(kl); if (k < 3) continue; int m = 8 - k;
                u64 K = 0; for (int j = 0; j < 8; j++) if (kl >> j & 1) K |= 1ULL << hi[j];
                Rm = R; Ncur = pc(R);
                double t0 = now(); double p0 = P_dp(K, m); double t1 = now();
                double p2 = P_dp(K, m + 1); double t2 = now();
                double p5 = P_dp(K, m + 3); double t3 = now();
                double v = chance(K, R, m, 2, 777); double t4 = now();
                printf("%lu %lu %d %.6f %.6f %.6f %.6f %.2f %.2f %.2f %.1f\n", H, K, m, p0, p2, p5, v,
                       1e3*(t1-t0), 1e3*(t2-t1), 1e3*(t3-t2), 1e3*(t4-t3));
            }
            fflush(stdout);
        }
    } else if (!strcmp(mode, "evalK")){                // H K d n, inner config for d-1 (shortlist n0 nmax extra z) topk
        u64 H = strtoull(argv[3],0,10), K = strtoull(argv[4],0,10); int d = atoi(argv[5]), n = atoi(argv[6]), a = 7;
        for (int q = 2; q < d; q++){ RC[q].shortlist = atoi(argv[a++]); RC[q].n0 = atoi(argv[a++]); RC[q].nmax = atoi(argv[a++]);
            RC[q].proxy_extra = atoi(argv[a++]); RC[q].z = atof(argv[a++]); }
        RC[1].v1topk = atoi(argv[a++]);
        u64 R = ((1ULL << NT) - 1) & ~H; int m = pc(H) - pc(K); double t = 0, sq = 0;
        for (int s = 0; s < n; s++){ double v = sample_value(K, R, m, d, 999, s); t += v; sq += v*v; }
        printf("K=%lu mean %.4f se %.4f\n", K, t/n, sqrt((sq/n - (t/n)*(t/n))/n));
    } else if (!strcmp(mode, "race")){                 // d, then per depth 2..d: shortlist n0 nmax proxy_extra z ; then v1topk
        int d = atoi(argv[3]), a = 4; COND = getenv("COND") != NULL;
        for (int q = 2; q <= d; q++){ RC[q].shortlist = atoi(argv[a++]); RC[q].n0 = atoi(argv[a++]); RC[q].nmax = atoi(argv[a++]);
            RC[q].proxy_extra = atoi(argv[a++]); RC[q].z = atof(argv[a++]); }
        RC[1].v1topk = atoi(argv[a++]);
        u64 H;
        while (scanf("%lu", &H) == 1){
            u64 R = ((1ULL << NT) - 1) & ~H, K; int nu = 0; race_v1 = 0;
            double t0 = now(); double v = race(H, R, d, 4242, &K, &nu);
            printf("%lu %.6f %lu %.3f %d %lld\n", H, v, K, now() - t0, nu, race_v1); fflush(stdout);
        }
    } else if (!strcmp(mode, "iecheck")){
        int n = atoi(argv[3]);
        for (int t = 0; t < n; t++){
            u64 H, R; random_state(8, 0, &H, &R); Rm = R; Ncur = pc(R);
            int m = 5; u64 K = 0; int k = 0; for (int c = 0; c < 64 && k < 3; c++) if (H >> c & 1){ K |= 1ULL << c; k++; }
            int cats[] = {0x30, 0x10, 0x20, 0x31, 0x32, 0x11, 0x21, 0x01, 0x3f};
            for (int i = 0; i < 9; i++){ CAT = cats[i]; double f = P_dp(K, m); CAT = cats[i] | 0x40; double sl = P_dp(K, m);
                printf("cat %02x fast %.6f slow %.6f%s\n", cats[i], f, sl, fabs(f-sl) > 1e-12 ? "  <-- DIFF" : ""); }
            CAT = 0x3f;
        }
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
    } else if (!strcmp(mode, "ubK")){                  // H K : category-split bound and clairvoyant bound
        u64 H = strtoull(argv[3],0,10), K = strtoull(argv[4],0,10), R = ((1ULL << NT) - 1) & ~H; int m = pc(H) - pc(K);
        double t0 = now(); double u = action_ub(K, R, m, pc(H), 9); double t1 = now();
        Rm = R; Ncur = pc(R); double c = P_dp(K, m + 5); double t2 = now();
        printf("category-split bound %.6f (%.2fs)   clairvoyant bound %.6f (%.2fs)\n", u, t1 - t0, c, t2 - t1);
    } else if (!strcmp(mode, "vsample")){             // H K n : unconditional draws -> "X win V1" lines (DFS_MAX_M=3)
        u64 H = strtoull(argv[3],0,10), K = strtoull(argv[4],0,10), R = ((1ULL << NT) - 1) & ~H; long long nn = atoll(argv[5]);
        int m = pc(H) - pc(K), cards[64], n = 0; for (int c = 0; c < 64; c++) if (R >> c & 1) cards[n++] = c;
        rs = 12345;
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
        { mach_timebase_info_data_t tb; mach_timebase_info(&tb); double f = (double)tb.numer / tb.denom * 1e-9;
          printf("  set_state_inc calls %lld: setup %.3fs clear %.3fs base %.3fs corrections %.3fs zeta %.3fs\n", ph_n, ph_t[0]*f, ph_t[1]*f, ph_t[2]*f, ph_t[3]*f, ph_t[4]*f); }
        printf("  P_dp1 layer max %d, maxabs count %.6g (2^53 = 9.007e15)\n  layer size hist (/64):", layer_max, maxabs); for (int i = 0; i < 17; i++) printf(" %lld", layer_hist[i]); printf("\n");
        if (SUFON){ printf("  node census (cat 8): expansions %lld, distinct nodes %lld (%.3f)\n", suf_total_all, suf_new_all, (double)suf_new_all / suf_total_all);
            for (int r = 14; r >= 2; r--) printf("    rank %2d: expansions %9lld distinct %.3f\n", r, suf_total[r], suf_total[r] ? (double)suf_new[r] / suf_total[r] : 0); }
        if (CATPROF) for (int w = 0; w < 9; w++) if (cp_calls[w]) printf("  cat %d: calls %lld miss %lld (%.1f%%) dp-states %lld time %.2fs (%.1f us/miss)\n", w, cp_calls[w], cp_miss[w], 100.0*cp_miss[w]/cp_calls[w], cp_states[w], cp_time[w], 1e6*cp_time[w]/(cp_miss[w]+1e-9));
    } else if (!strcmp(mode, "exact2")){               // exact value of openings (stdin masks) with 2 discards
        load_group(argv[1]); int verbose = argc > 3; DFS_MAX_M = 0;
        if (getenv("DFSMAX")) DFS_MAX_M = atoi(getenv("DFSMAX"));
        u64 H;
        while (scanf("%lu", &H) == 1){
            u64 K; int ne, pc1, pc2; double t0 = now(); ex_v1 = ex_orbits = 0;
            cert_pruned = 0; cert_samples = 0;
            double v = exact2(H, &K, &ne, &pc1, &pc2, verbose);
            printf("%lu %.9f %lu %.1fs exact_actions=%d pruned_cat=%d pruned_full=%d orbits=%lld v1=%lld", H, v, K, now() - t0, ne, pc1, pc2, ex_orbits, ex_v1);
            if (CERT_DELTA > 0) printf(" cert_delta=%g cert_pruned=%d cert_samples=%lld", CERT_DELTA, cert_pruned, cert_samples);
            printf("\n");
            fflush(stdout);
        }
    } else if (!strcmp(mode, "pk2")){                  // H K R m -> dp, dfs
        u64 H = strtoull(argv[3],0,10), K = strtoull(argv[4],0,10), R = strtoull(argv[5],0,10); int m = atoi(argv[6]);
        printf("set_state=%d nrel=%d\n", set_state(H, R), nrel);
        printf("dp %.12f dfs %.12f\n", P_dp(K, m), P_dfs(K, m));
        printf("dfs again %.12f\n", P_dfs(K, m));
    } else if (!strcmp(mode, "time_p")){              // per-keep cost of DP vs DFS by m
        int n = atoi(argv[3]);
        for (int m = 1; m <= 5; m++){
            double td = 0, tf = 0;
            for (int t = 0; t < n; t++){
                u64 H, R; random_state(8, 5, &H, &R); if (set_state(H, R)){ t--; continue; }
                u64 K = 0; int k = 0; for (int c = 0; c < 64 && k < 8 - m; c++) if (H >> c & 1){ K |= 1ULL << c; k++; }
                double t0 = now(); P_dp(K, m); double t1 = now(); P_dfs(K, m); double t2 = now();
                td += t1 - t0; tf += t2 - t1;
            }
            printf("m=%d  DP %8.1f us   DFS %10.1f us\n", m, 1e6 * td / n, 1e6 * tf / n);
        }
    } else if (!strcmp(mode, "bench_v1")){             // n random states: time + values, written to stdout
        int n = atoi(argv[3]), hand = atoi(argv[4]), removed = atoi(argv[5]); TOPK = argc > 6 ? atoi(argv[6]) : 0;
        if (argc > 7) DFS_MAX_M = atoi(argv[7]);
        if (getenv("NOCAT")) USE_CATUB = 0;
        u64 seedsave = rs; double t0 = now(), sum = 0;
        for (int t = 0; t < n; t++){ u64 H, R; random_state(hand, removed, &H, &R); double v = V1(H, R, NULL); sum += v; printf("%.12f\n", v); }
        fprintf(stderr, "bench_v1 topk=%d: %d states, %.3f ms/state, mean %.5f, exact keeps/state %.1f, cat bounds/state %.1f, cat cache hit %.0f%%\n",
                TOPK, n, 1000 * (now() - t0) / n, sum / n, (double)v1_evals / (v1_calls ? v1_calls : 1), (double)catub_calls / (v1_calls ? v1_calls : 1), 100.0 * cat_hits / (cat_hits + cat_miss + 1e-9));
        (void)seedsave;
    } else if (!strcmp(mode, "solve")){                // solve openings read from stdin as masks
        // args: d samples_d2 samples_d3 samples_d4 short_d2 short_d3 short_d4 topk slack
        int d = atoi(argv[3]);
        for (int i = 2; i <= 4; i++){ SAMPLES[i] = atoi(argv[2 + i]); SHORTLIST[i] = atoi(argv[5 + i]); }
        TOPK = atoi(argv[10]); SLACK = atof(argv[11]);
        u64 H;
        while (scanf("%lu", &H) == 1){
            u64 R = ((NT == 64) ? ~0ULL : ((1ULL << NT) - 1)) & ~H, K;
            double t0 = now(); vd_actions = 0; v1_calls = 0;
            double v = Vd(H, R, d, 12345, &K);
            printf("%lu %.9f %lu %.2f %lld %lld\n", H, v, K, now() - t0, vd_actions, v1_calls); fflush(stdout);
        }
    }
    return 0;
}
