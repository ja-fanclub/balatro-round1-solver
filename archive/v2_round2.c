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

typedef uint64_t u64;
typedef unsigned __int128 u128;

static int NT, NE, RULE;                 // RULE 0: target 300; RULE 1: Plasma
static int trank[64], tsuit[64];
static int byRS[15][4];
static u64 *E;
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
static void ht_add(HT *h, u128 k, double v){
    u64 x = (u64)k * 0x9E3779B97F4A7C15ULL ^ (u64)(k >> 64) * 0xC2B2AE3D27D4EB4FULL;
    unsigned i = (unsigned)(x >> 46) & (HCAP - 1);
    while (h->used[i]){ if (h->key[i] == k){ h->val[i] += v; return; } i = (i + 1) & (HCAP - 1); }
    h->used[i] = 1; h->key[i] = k; h->val[i] = v; h->list[h->n++] = i;
    if (h->n > HCAP * 3 / 4){ fprintf(stderr, "hash table full\n"); exit(2); }
}

static u64 Rm;   // current remaining deck
static int Ncur;
long long dp_states = 0, dp_calls = 0;

static double P_dp(u64 K, int m){
    if (m > Ncur) return 0;
    int kmask[15] = {0}, rmask[15] = {0};
    for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++){ int t = byRS[r][s]; if (t < 0) continue;
        if (K >> t & 1) kmask[r] |= 1 << s; else if (Rm >> t & 1) rmask[r] |= 1 << s; }
    int Kb[4][16], Rb[4][16], Rall[16];      // cards at ranks strictly below r
    for (int s = 0; s < 4; s++){ Kb[s][2] = Rb[s][2] = 0; }
    Rall[2] = 0;
    for (int r = 3; r <= 15; r++){ for (int s = 0; s < 4; s++){
            Kb[s][r] = Kb[s][r-1] + (kmask[r-1] >> s & 1); Rb[s][r] = Rb[s][r-1] + (rmask[r-1] >> s & 1); }
        Rall[r] = Rall[r-1] + pc(rmask[r-1]); }
    HT *cur = &HA, *nxt = &HB; ht_clear(cur); ht_clear(nxt);
    St z; memset(&z, 0, sizeof z); ht_add(cur, pack(&z), 1.0);
    double win = 0;
    dp_calls++;
    for (int r = 14; r >= 2; r--){
        int ch = chipOf(r), cf = r > 2 ? chipOf(r-1) : 0;
        for (int it = 0; it < cur->n; it++){
            int slot = cur->list[it]; double w = cur->val[slot]; St st; unpack(cur->key[slot], &st);
            int left = m - st.drawn;
            int sub = rmask[r];
            while (1){
                int k = pc(sub);
                if (k <= left){
                    St ns = st; ns.drawn += k;
                    int pres = kmask[r] | sub, c = pc(pres), won = 0;
                    if (RULE == 0){
                        if (c >= 4) won = 1;
                        if (c >= 3 && ns.bp && 3*ch + 2*ns.bp >= 35) won = 1;
                        if (c >= 2 && ns.bt && 3*ns.bt + 2*ch >= 35) won = 1;
                        if (c >= 3 && ch > ns.bt) ns.bt = ch;
                        if (c >= 2 && ch > ns.bp) ns.bp = ch;
                        if (r >= 8){ ns.grun = c ? ns.grun + 1 : 0; if (ns.grun >= 5) won = 1; }
                        for (int s = 0; s < 4; s++){
                            if (pres >> s & 1){
                                if (ns.cnt[s] < 5){
                                    if (ns.cnt[s] == 4){ if (ns.sum[s] + ch >= 40) won = 1; ns.cnt[s] = 5; ns.sum[s] = 0; }
                                    else { ns.cnt[s]++; ns.sum[s] += ch; }
                                }
                                if (r <= 9){ ns.run[s]++; if (ns.run[s] >= 5) won = 1; }   // SFs with high >= T are flushes with S>=40
                                if (r == 14) ns.hA[s] = 1;
                                if (r == 2 && ns.run[s] >= 4 && ns.hA[s]) won = 1;          // A-2-3-4-5 suited
                            } else if (r <= 9) ns.run[s] = 0;
                        }
                    } else {
                        if (c >= 4) won = 1;
                        if (c >= 3 && (ch >= 6 || ns.bp)) won = 1;                  // trips S>=16, or full house
                        if (c >= 2 && ns.bt) won = 1;                                // full house
                        if (c >= 2 && ns.bp && ns.bp + ch >= 14) won = 1;            // two pair S>=27
                        if (c >= 3 && ch > ns.bt) ns.bt = ch;
                        if (c >= 2 && ch > ns.bp) ns.bp = ch;
                        ns.grun = c ? ns.grun + 1 : 0; if (ns.grun >= 5) won = 1;    // any straight
                        if (r == 14 && c) ns.anyA = 1;
                        if (r == 2 && ns.grun >= 4 && ns.anyA) won = 1;
                        for (int s = 0; s < 4; s++) if ((pres >> s & 1) && ns.cnt[s] < 5){ if (++ns.cnt[s] == 5) won = 1; }  // any flush
                    }
                    if (won){ win += w * binom(Rall[r], left - k); }
                    else {
                        int rem = m - ns.drawn;
                        if (rem <= Rall[r] && r > 2){
                            for (int s = 0; s < 4; s++){
                                int fut = Kb[s][r] + (rem < Rb[s][r] ? rem : Rb[s][r]);
                                if (RULE == 0){
                                    if (ns.cnt[s] < 5 && ns.cnt[s] + fut < 5){ ns.cnt[s] = 5; }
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
                            ht_add(nxt, pack(&ns), w);
                        }
                    }
                }
                if (sub == 0) break;
                sub = (sub - 1) & rmask[r];
            }
        }
        dp_states += cur->n;
        HT *t = cur; cur = nxt; nxt = t; ht_clear(nxt);
    }
    return win / binom(Ncur, m);
}

// ======================================================================= per-state structure
static u64 Hm; static int HS, hidx[16];
static int nrel; static u64 relH[20000], relA[20000]; static unsigned char relAc[20000];
static int relHl[20000];                     // hand part as local mask (bits = positions in hidx)
static double F[1024][6];                    // F[kl][j]: # edges with hand part subset of kl, |deck part| = j
static int U[6][1024];                       // U[m][kl]: union of hand parts subset of kl with |deck part| <= m

static int set_state(u64 H, u64 R){          // returns 1 if H already wins
    Hm = H; Rm = R; Ncur = pc(R); HS = 0;
    for (int c = 0; c < 64; c++) if (H >> c & 1) hidx[HS++] = c;
    nrel = 0; u64 HR = H | R;
    for (int i = 0; i < NE; i++){ u64 e = E[i]; if (e & ~HR) continue;
        u64 a = e & ~H; if (!a) return 1;
        relH[nrel] = e & H; relA[nrel] = a; relAc[nrel] = pc(a);
        int l = 0; for (int j = 0; j < HS; j++) if (e >> hidx[j] & 1) l |= 1 << j;
        relHl[nrel] = l; nrel++; }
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

static int DFS_MAX_M = 3;                     // hybrid: DFS for small draws, DP otherwise
static double P_exact(u64 K, int m){ return m <= DFS_MAX_M ? P_dfs(K, m) : P_dp(K, m); }

// ======================================================================= V1
typedef struct { u64 K; int m; double ub; } Cand;
static int cmp_cand(const void *a, const void *b){ double x = ((Cand*)a)->ub, y = ((Cand*)b)->ub; return x < y ? 1 : x > y ? -1 : 0; }

long long v1_calls = 0, v1_evals = 0;
static int TOPK = 0;                          // 0 = exact; k>0 = evaluate only the k best-bounded keeps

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
    qsort(cs, nc, sizeof(Cand), cmp_cand);
    double best = 0; u64 bk = 0;
    for (int i = 0; i < nc; i++){
        if (cs[i].ub <= best) break;
        if (TOPK && i >= TOPK) break;
        v1_evals++;
        double p = P_exact(cs[i].K, cs[i].m);
        if (p > best){ best = p; bk = cs[i].K; }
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

// ======================================================================= drivers
static void random_state(int hand, int removed, u64 *H, u64 *R){
    int p[64]; for (int i = 0; i < NT; i++) p[i] = i;
    for (int i = NT - 1; i > 0; i--){ int j = xr() % (i + 1); int t = p[i]; p[i] = p[j]; p[j] = t; }
    *H = 0; *R = 0;
    for (int i = 0; i < hand; i++) *H |= 1ULL << p[i];
    for (int i = hand + removed; i < NT; i++) *R |= 1ULL << p[i];
}
static double now(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + 1e-9 * t.tv_nsec; }

int main(int argc, char **argv){
    if (argc < 3){ fprintf(stderr, "usage: v2 problem.prob mode ...\n"); return 1; }
    load(argv[1]); const char *mode = argv[2];
    if (!strcmp(mode, "validate")){                    // DP vs DFS on random keeps
        int n = atoi(argv[3]), hand = atoi(argv[4]); double md = 0; int done = 0;
        while (done < n){
            u64 H, R; random_state(hand, xr() % 6, &H, &R);
            if (set_state(H, R)) continue;
            int m = 1 + xr() % 5; u64 K = 0; int k = 0;
            for (int c = 0; c < 64 && k < hand - m; c++) if ((H >> c & 1) && (xr() & 1)){ K |= 1ULL << c; k++; }
            for (int c = 0; c < 64 && k < hand - m; c++) if ((H >> c & 1) && !(K >> c & 1)){ K |= 1ULL << c; k++; }
            double a = P_dp(K, m), b = P_dfs(K, m); if (fabs(a - b) > md) md = fabs(a - b);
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
        u64 seedsave = rs; double t0 = now(), sum = 0;
        for (int t = 0; t < n; t++){ u64 H, R; random_state(hand, removed, &H, &R); double v = V1(H, R, NULL); sum += v; printf("%.12f\n", v); }
        fprintf(stderr, "bench_v1 topk=%d: %d states, %.3f ms/state, mean %.5f, keeps evaluated/state %.1f\n",
                TOPK, n, 1000 * (now() - t0) / n, sum / n, (double)v1_evals / (v1_calls ? v1_calls : 1));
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
