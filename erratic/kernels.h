// Erratic deck kernels. Included by v2.c only when it is compiled with -DERRATIC (the separate binary v2e, built by
// erratic/build.sh); the normal v2 build never sees this file, so the other decks pay nothing for it.
//
// An Erratic deck is a multiset: a card type (rank, suit) can have 0..7 copies, and a rank up to 15 cards. Physical
// cards keep one bit each; RSM[r][s] is the mask of all copies of (r, s). The DPs count per (rank, suit) instead of
// using one bit per suit, and track one new winning hand: a Flush House (three of a rank and two of another, all of
// one suit: (140 + chips) x 14 >= 2,128, always wins). Five of a Kind and Flush Five contain four of a kind, which
// already wins, so they add no minimal winning sets.

// Generic rank-sweep DP (any set of tracked suits), RULE 0 only. Same structure as P_dp_t; per rank, every explicit
// suit s draws e_s of its rc[r][s] deck cards (weight C(rc, e_s)) instead of a subset of one card per suit.
typedef struct { int drawn, grun, bt, bp, cnt[4], sum[4], run[4], hA[4], ft[4], fp[4]; } StE;
static u128 packE(const StE *s){
    u128 k = (u128)s->drawn | ((u128)s->grun << 4) | ((u128)s->bt << 8) | ((u128)s->bp << 12);
    for (int i = 0; i < 4; i++){
        u128 x = (u128)s->cnt[i] | ((u128)s->sum[i] << 3) | ((u128)s->run[i] << 9) | ((u128)s->hA[i] << 12)
               | ((u128)s->ft[i] << 13) | ((u128)s->fp[i] << 14);
        k |= x << (16 + 16*i);
    }
    return k;
}
static void unpackE(u128 k, StE *s){
    s->drawn = (int)(k & 15); s->grun = (int)((k >> 4) & 7); s->bt = (int)((k >> 8) & 15); s->bp = (int)((k >> 12) & 15);
    for (int i = 0; i < 4; i++){ u64 x = (u64)(k >> (16 + 16*i)) & 0xffff;
        s->cnt[i] = x & 7; s->sum[i] = (x >> 3) & 63; s->run[i] = (x >> 9) & 7; s->hA[i] = (x >> 12) & 1;
        s->ft[i] = (x >> 13) & 1; s->fp[i] = (x >> 14) & 3; }
}
static double P_dp_err(u64 K, int m){
    if (m > Ncur) return 0;
    const int useRank = CAT >> 4 & 1, useStr = CAT >> 5 & 1;
    int kc[15][4], rc[15][4];
    for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++){ kc[r][s] = pc(K & RSM[r][s]); rc[r][s] = pc(Rm & ~K & RSM[r][s]); }
    int Kb[4][16], Rb[4][16], Rall[16];                 // cards at ranks strictly below r
    for (int s = 0; s < 4; s++) Kb[s][2] = Rb[s][2] = 0;
    Rall[2] = 0;
    for (int r = 3; r <= 15; r++){ int t = 0;
        for (int s = 0; s < 4; s++){ Kb[s][r] = Kb[s][r-1] + kc[r-1][s]; Rb[s][r] = Rb[s][r-1] + rc[r-1][s]; t += rc[r-1][s]; }
        Rall[r] = Rall[r-1] + t; }
    int GEXP = CAT & 15;
    int EXP = (CAT & 0x40) ? 15 : GEXP;
    int othersCount = !(CAT & 0x40) && (CAT & 0x30) && EXP != 15;
    if (!othersCount && EXP != 15){
        int other = 0;
        for (int r = 2; r <= 14; r++) for (int s = 0; s < 4; s++) if (!(EXP >> s & 1)) other += rc[r][s];
        for (int r = 2; r <= 15; r++){ int t = other; for (int q = 0; q < 4; q++) if (CAT >> q & 1) t += Rb[q][r]; Rall[r] = t; }
    }
    int availO[15], kall[15];
    for (int r = 2; r <= 14; r++){ availO[r] = 0; kall[r] = 0;
        for (int s = 0; s < 4; s++){ kall[r] += kc[r][s]; if (othersCount && !(EXP >> s & 1)) availO[r] += rc[r][s]; } }
    int es[4], nes = 0; for (int s = 0; s < 4; s++) if (EXP >> s & 1) es[nes++] = s;
    HT *cur = &HA, *nxt = &HB; ht_clear(cur); ht_clear(nxt);
    HMASK = m <= 5 ? (1 << 14) - 1 : (m <= 7 ? (1 << 18) - 1 : HCAP - 1);
    StE z; memset(&z, 0, sizeof z); ht_add(cur, packE(&z), 1.0);
    double win = 0;
    for (int r = 14; r >= 2; r--){
        int ch = chipOf(r), cf = r > 2 ? chipOf(r-1) : 0;
        for (int it = 0; it < cur->n; it++){
            int slot = cur->list[it]; double w = cur->val[slot]; StE st; unpackE(cur->key[slot], &st);
            int left = m - st.drawn;
            int e[4] = {0, 0, 0, 0}, kk = 0;               // e[i]: cards drawn of explicit suit es[i]; kk: other cards
            while (1){
                int ex = 0; double wk = w;
                for (int i = 0; i < nes; i++){ ex += e[i]; wk *= Cb[rc[r][es[i]]][e[i]]; }
                if (availO[r]) wk *= binom(availO[r], kk);
                int k = ex + kk;
                if (k <= left){
                    StE ns = st; ns.drawn += k;
                    int c = kall[r] + k, won = 0, pg[4] = {0, 0, 0, 0};
                    for (int i = 0; i < nes; i++) pg[es[i]] = e[i];
                    for (int s = 0; s < 4; s++) pg[s] += kc[r][s];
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
                        int p = pg[s];                        // cards of suit s at this rank
                        if (p){
                            for (int q = 0; q < p; q++) if (ns.cnt[s] < 5){
                                if (ns.cnt[s] == 4){ if (ns.sum[s] + ch >= 40) won = 1; ns.cnt[s] = 5; ns.sum[s] = 0; }
                                else { ns.cnt[s]++; if (ns.sum[s] < 63) ns.sum[s] += ch; }
                            }
                            if (r <= 9){ ns.run[s]++; if (ns.run[s] >= 5) won = 1; }
                            if (r == 14) ns.hA[s] = 1;
                            if (r == 2 && ns.run[s] >= 4 && ns.hA[s]) won = 1;
                            if (p >= 2){                      // Flush House: a suited triple and another suited pair
                                if (ns.fp[s] < 2) ns.fp[s]++;
                                if (p >= 3) ns.ft[s] = 1;
                                if (ns.ft[s] && ns.fp[s] >= 2) won = 1;
                            }
                        } else if (r <= 9) ns.run[s] = 0;
                    }
                    if (won){ win += wk * binom(Rall[r], left - k); }
                    else {
                        int rem = m - ns.drawn;
                        if (rem <= Rall[r] && r > 2){
                            for (int s = 0; s < 4; s++){
                                if (!(CAT >> s & 1)) continue;
                                int fut = Kb[s][r] + (rem < Rb[s][r] ? rem : Rb[s][r]);
                                if (ns.cnt[s] < 5 && ns.cnt[s] + fut < 5){ ns.cnt[s] = 5; }
                                if (ns.cnt[s] < 5 && ns.sum[s] < 63){
                                    int need = 5 - ns.cnt[s];
                                    if (ns.sum[s] + need * cf < 40) ns.cnt[s] = 5;
                                    else if (ns.sum[s] + need * 2 >= 40) ns.sum[s] = 63;
                                }
                                if (ns.cnt[s] == 5) ns.sum[s] = 0;
                                if (!(ns.hA[s] && (r > 5 ? fut >= 4 : (ns.run[s] >= 6 - r && fut >= r - 2)))) ns.hA[s] = 0;
                                if (ns.run[s] + fut < (ns.hA[s] ? 4 : 5)) ns.run[s] = 0;
                            }
                            if (r <= 8) ns.grun = 0;
                            if (ns.bp && 3*cf + 2*ns.bp < 35) ns.bp = 0;
                            if (ns.bt && 3*ns.bt + 2*cf < 35) ns.bt = 0;
                            ht_add(nxt, packE(&ns), wk);
                        }
                    }
                }
                if (++kk <= availO[r]) continue;      // next combination: kk fastest, then e[0], e[1], ...
                kk = 0;
                int i = 0; while (i < nes && ++e[i] > rc[r][es[i]]){ e[i] = 0; i++; }
                if (i == nes) break;
            }
        }
        dp_states += cur->n;
        HT *t = cur; cur = nxt; nxt = t; ht_clear(nxt);
    }
    return win / binom(Ncur, m);
}

// Category memo for Erratic: keys of up to 256 bits (per rank and suit counts), own table.
#define ECAP (1 << 19)
typedef struct { u64 k[4]; double v; } EEnt;
static EEnt *etab; static unsigned char *eused; static int efill = 0;
typedef struct { u64 w[4]; int bit; } KeyB;
static inline void kput(KeyB *b, unsigned v, int n){
    for (int i = 0; i < n; i++, b->bit++) if (v >> i & 1) b->w[b->bit >> 6] |= 1ULL << (b->bit & 63); }
static double catP_err(u64 K, int m, int which){
    if (!etab){ etab = malloc(ECAP * sizeof(EEnt)); eused = calloc(ECAP, 1); }
    int ks[15][4], rs[15][4], kc[15], rc[15];
    for (int r = 2; r <= 14; r++){ kc[r] = rc[r] = 0;
        for (int s = 0; s < 4; s++){ ks[r][s] = pc(K & RSM[r][s]); rs[r][s] = pc(Rm & ~K & RSM[r][s]); kc[r] += ks[r][s]; rc[r] += rs[r][s]; } }
    KeyB b; memset(&b, 0, sizeof b);
    kput(&b, which < 4 ? 0 : (which >= 8 ? 8 : which), 4); kput(&b, m, 5);
    if (which < 4){ int s = which, sn = 0;               // flush only: the suit's counts and #other deck cards
        for (int r = 2; r <= 14; r++){ kput(&b, ks[r][s], 3); kput(&b, rs[r][s], 3); sn += rs[r][s]; }
        kput(&b, Ncur - sn, 7); }
    else if (which >= 8){ int s = which - 8;             // suit s + ranks + straights: suit and other counts per rank
        for (int r = 2; r <= 14; r++){ kput(&b, ks[r][s], 3); kput(&b, rs[r][s], 3); kput(&b, kc[r] - ks[r][s], 4); kput(&b, rc[r] - rs[r][s], 4); } }
    else if (which == 5){ for (int r = 2; r <= 14; r++){ kput(&b, kc[r] > 0, 1); kput(&b, rc[r], 4); } }
    else { for (int r = 2; r <= 14; r++){ kput(&b, kc[r], 4); kput(&b, rc[r], 4); } }
    u64 x = (b.w[0] ^ b.w[2] * 0xC2B2AE3D27D4EB4FULL) * 0x9E3779B97F4A7C15ULL ^ (b.w[1] ^ b.w[3] * 0x165667B19E3779F9ULL) * 0xD6E8FEB86659FD93ULL;
    unsigned i = (unsigned)(x >> 40) & (ECAP - 1);
    while (eused[i]){ if (!memcmp(etab[i].k, b.w, sizeof b.w)) { cat_hits++; return etab[i].v; } i = (i + 1) & (ECAP - 1); }
    cat_miss++;
    int save = CAT; CAT = which >= 8 ? ((1 << (which - 8)) | 0x30) : which == 6 ? 0x30 : 1 << which;
    double v = USE_DP1 ? P_dp1(K, m) : P_dp_err(K, m); CAT = save;
    if (efill > ECAP * 0.7){ memset(eused, 0, ECAP); efill = 0;
        i = (unsigned)(x >> 40) & (ECAP - 1); }
    while (eused[i]) i = (i + 1) & (ECAP - 1);
    eused[i] = 1; memcpy(etab[i].k, b.w, sizeof b.w); etab[i].v = v; efill++;
    return v;
}
