// Exact last-layer value V1(H, R) = max_{K subset H, 3<=|K|<=7} P(K u Y contains an edge),
// Y uniform m-subset of R, m = 8-|K|.  Single-copy decks (Standard/Painted/Abandoned/Plasma).
// Counting: non-winning draws = sum_j I_j * C(blanks, m-j), I_j = independent j-sets of the
// completion hypergraph on its live cards (DFS). Union bound prunes hopeless keeps.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

typedef uint64_t u64;
static u64 *E; static int NE;
static double C[64][64];

static int pc(u64 x){ return __builtin_popcountll(x); }

// ---- independent-set counting on live cards (remapped to 0..n-1)
static int n_live; static u64 *byTop[64]; static int nTop[64], capTop[64];
static long long Icnt[6]; static int M;

static void dfs(int start, u64 S, int s){
    Icnt[s]++;
    if (s == M) return;
    for (int c = start; c < n_live; c++){
        u64 S2 = S | (1ULL<<c); int ok = 1;
        for (int i = 0; i < nTop[c]; i++) if ((byTop[c][i] & ~S2) == 0){ ok = 0; break; }
        if (ok) dfs(c+1, S2, s+1);
    }
}

static long long nodes_total = 0;

// probability that K u Y wins
static double probK(u64 K, u64 R, int m, double best){
    int N = pc(R);
    u64 KR = K | R;
    static u64 A[20000]; int na = 0; double ub = 0;
    for (int i = 0; i < NE; i++){
        u64 e = E[i];
        if ((e & ~KR) == 0){
            u64 a = e & ~K; int k = pc(a);
            if (k <= m){ A[na++] = a; ub += C[N-k][m-k]; }
        }
    }
    ub /= C[N][m];
    if (ub <= best) return -1;                       // cannot beat the incumbent
    u64 L = 0; for (int i = 0; i < na; i++) L |= A[i];
    // remap live cards
    int map[64]; n_live = 0;
    for (int c = 0; c < 64; c++) if (L >> c & 1) map[c] = n_live++;
    for (int c = 0; c < n_live; c++) nTop[c] = 0;
    for (int i = 0; i < na; i++){
        u64 a = A[i], b = 0; int top = 0;
        while (a){ int c = __builtin_ctzll(a); a &= a-1; b |= 1ULL<<map[c]; top = map[c]; }
        if (nTop[top] == capTop[top]){ capTop[top] = capTop[top]*2+16; byTop[top] = realloc(byTop[top], capTop[top]*sizeof(u64)); }
        byTop[top][nTop[top]++] = b;
    }
    memset(Icnt, 0, sizeof Icnt); M = m;
    dfs(0, 0, 0);
    int blanks = N - n_live; double nonwin = 0;
    for (int j = 0; j <= m; j++) nonwin += (double)Icnt[j] * C[blanks][m-j];
    for (int j = 0; j <= m; j++) nodes_total += Icnt[j];
    return 1.0 - nonwin / C[N][m];
}

static double V1(u64 H, u64 R, u64 *bestK){
    for (int i = 0; i < NE; i++) if ((E[i] & ~H) == 0) return 1.0;
    double best = 0; *bestK = 0;
    // enumerate keeps by bit-subsets of H
    int idx[8], n = 0; for (int c = 0; c < 64; c++) if (H >> c & 1) idx[n++] = c;
    for (int mask = 0; mask < (1<<n); mask++){
        int k = __builtin_popcount(mask); if (k < n-5 || k >= n) continue;
        u64 K = 0; for (int j = 0; j < n; j++) if (mask >> j & 1) K |= 1ULL<<idx[j];
        double p = probK(K, R, n-k, best);
        if (p > best){ best = p; *bestK = K; }
    }
    return best;
}

static u64 rng = 88172645463325252ULL;
static u64 xr(void){ rng ^= rng<<13; rng ^= rng>>7; rng ^= rng<<17; return rng; }

int main(int argc, char **argv){
    for (int n = 0; n < 64; n++){ C[n][0] = 1; for (int k = 1; k <= n; k++) C[n][k] = C[n-1][k-1] + (k<n ? C[n-1][k] : 0); }
    FILE *f = fopen(argv[1], "r"); int ncard; if (fscanf(f, "%d %d", &ncard, &NE) != 2) return 1;
    E = malloc(NE*sizeof(u64)); for (int i = 0; i < NE; i++) if (fscanf(f, "%lu", &E[i]) != 1) return 1; fclose(f);
    if (argc > 2 && strcmp(argv[2], "query") == 0){        // read "H R" pairs from stdin
        u64 H, R, K;
        while (scanf("%lu %lu", &H, &R) == 2){ double v = V1(H, R, &K); printf("%.12f %lu\n", v, K); }
        return 0;
    }
    if (argc > 2 && strcmp(argv[2], "pk") == 0){           // read "K R m" triples: P for one keep
        u64 K, R; int m;
        while (scanf("%lu %lu %d", &K, &R, &m) == 3) printf("%.12f\n", probK(K, R, m, -1));
        return 0;
    }
    int removed = argc > 3 ? atoi(argv[3]) : 5, trials = argc > 2 ? atoi(argv[2]) : 200;
    clock_t t0 = clock(); double sum = 0;
    for (int t = 0; t < trials; t++){
        int perm[64]; for (int i = 0; i < ncard; i++) perm[i] = i;
        for (int i = ncard-1; i > 0; i--){ int j = xr() % (i+1); int x = perm[i]; perm[i] = perm[j]; perm[j] = x; }
        u64 H = 0, R = 0;
        for (int i = 0; i < 8; i++) H |= 1ULL<<perm[i];
        for (int i = 8+removed; i < ncard; i++) R |= 1ULL<<perm[i];
        u64 K; sum += V1(H, R, &K);
    }
    double sec = (double)(clock()-t0)/CLOCKS_PER_SEC;
    printf("%d random d=1 states (%d cards removed): mean V1 = %.4f, %.3f ms/state, %.0f DFS nodes/state\n",
           trials, removed, sum/trials, 1000*sec/trials, (double)nodes_total/trials);
    return 0;
}
