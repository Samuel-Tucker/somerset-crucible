// algo_hinge.cpp — S9 "algorithm hinge" engine
//   Arm A  : thronglet island colony (24 islands x 608 = 14,592 organisms, ATP starvation,
//            ring migration, surprise-gated Meme64 exchange, Baldwin motif distillation)
//   Arm B2 : flat single-population ES (same code, islands=1 pop=14592 mode=trunc atp=0 meme=0)
//
// Arenas
//   P1  exact non-affine multi-output Boolean circuit synthesis (n = 4..5, m = 2)
//   P2  sorting networks, exact 0-1 principle (N = 8..10)
//
// Build: g++ -O3 -march=native -std=c++17 -o algo_hinge algo_hinge.cpp
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <ctime>
#include <string>
#include <vector>
#include <algorithm>
#include <unordered_map>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

// ---------------------------------------------------------------- RNG
struct Rng {
  u64 s;
  explicit Rng(u64 seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
  inline u64 next() {
    s += 0x9E3779B97F4A7C15ull;
    u64 z = s;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  inline u32 below(u32 k) { return (u32)(next() % (k ? k : 1)); }
  inline double real() { return (double)(next() >> 11) / 9007199254740992.0; }
  inline bool coin(double p) { return real() < p; }
};

static inline int popc32(u32 x) { return __builtin_popcount(x); }
static inline int popc64(u64 x) { return __builtin_popcountll(x); }

// ---------------------------------------------------------------- constants
static const int MAXCOD = 32;
static const int MAXG1 = 24;              // P1 max gates
static const int MAXG2 = 32;              // P2 max comparators
static const int MAXW1 = 5 + 2 + MAXG1 + 1;
static const int MAXW2 = 10;
static const int MAXROWW = 16;            // 1024 input vectors / 64

struct Genome { u16 cod[MAXCOD]; u8 len; u8 tap[2]; };

// ---------------------------------------------------------------- targets
struct T1 { char id[48]; int n, m, gbudget, refgates; u32 tt[2]; char kind[24]; };
struct T2 { char id[48]; int N, cbudget; };
static std::vector<T1> g_t1;
static std::vector<T2> g_t2;

// precomputed input masks
static u32 g_inmask[6][5];                // [nrows][input bit]
static u64 g_p2init[11][MAXW2][MAXROWW];  // [N][wire][word]
static int N_WIRES = 10;

static void init_masks() {
  for (int n = 1; n <= 5; ++n) {
    int nrows = 1 << n;
    for (int i = 0; i < n; ++i) {
      u32 mm = 0;
      for (int x = 0; x < nrows; ++x) if ((x >> i) & 1) mm |= (1u << x);
      g_inmask[n][i] = mm;
    }
  }
  for (int N = 2; N <= 10; ++N) {
    int nrows = 1 << N, nw = (nrows + 63) / 64;
    for (int i = 0; i < N; ++i) for (int j = 0; j < nw; ++j) g_p2init[N][i][j] = 0;
    for (int x = 0; x < nrows; ++x)
      for (int i = 0; i < N; ++i)
        if ((x >> i) & 1) g_p2init[N][i][x >> 6] |= (1ull << (x & 63));
  }
}

// ---------------------------------------------------------------- P1 evaluation
struct Ev1 { double fit; int cost, eff, depth, dead; bool correct; u32 out[2]; };

static Ev1 eval_p1(const Genome& g, const T1& t) {
  const int n = t.n, nrows = 1 << n;
  const u32 all = (nrows >= 32) ? 0xFFFFFFFFu : ((1u << nrows) - 1u);
  u32 w[MAXW1];
  int dep[MAXW1];
  for (int i = 0; i < n; ++i) { w[i] = g_inmask[n][i]; dep[i] = 0; }
  w[n] = 0; dep[n] = 0;
  w[n + 1] = all; dep[n + 1] = 0;
  int len = g.len; if (len < 1) len = 1; if (len > MAXG1) len = MAXG1;
  for (int k = 0; k < len; ++k) {
    int avail = n + 2 + k;
    u16 c = g.cod[k];
    int op = c & 7; if (op > 4) op -= 5;
    int a = ((c >> 3) & 31) % avail;
    int b = ((c >> 8) & 31) % avail;
    u32 v; int d;
    switch (op) {
      case 0: v = w[a] ^ w[b]; d = std::max(dep[a], dep[b]) + 1; break;
      case 1: v = w[a] & w[b]; d = std::max(dep[a], dep[b]) + 1; break;
      case 2: v = w[a] | w[b]; d = std::max(dep[a], dep[b]) + 1; break;
      case 3: v = w[a] & (~w[b] & all); d = std::max(dep[a], dep[b]) + 1; break;
      default: v = (~w[a]) & all; d = dep[a] + 1; break;
    }
    w[n + 2 + k] = v; dep[n + 2 + k] = d;
  }
  int t0 = g.tap[0] % (n + 2 + len);
  int t1 = g.tap[1] % (n + 2 + len);
  Ev1 e;
  e.out[0] = w[t0]; e.out[1] = w[t1];
  e.correct = (w[t0] == t.tt[0]) && (w[t1] == t.tt[1]);
  // reachability once (effective gates / dead code / depth)
  int mark[MAXCOD];
  for (int k = 0; k < len; ++k) mark[k] = 0;
  for (int o = 0; o < 2; ++o) { int tp = o ? t1 : t0; if (tp >= n + 2) mark[tp - (n + 2)] = 1; }
  for (int k = len - 1; k >= 0; --k) {
    if (!mark[k]) continue;
    int avail = n + 2 + k;
    u16 c = g.cod[k];
    int a = ((c >> 3) & 31) % avail, b = ((c >> 8) & 31) % avail;
    if (a >= n + 2) mark[a - (n + 2)] = 1;
    if (b >= n + 2) mark[b - (n + 2)] = 1;
  }
  int eff = 0, dead = 0, dmax = 0;
  for (int k = 0; k < len; ++k) {
    if (mark[k]) { eff++; if (dep[n + 2 + k] > dmax) dmax = dep[n + 2 + k]; }
    else dead++;
  }
  e.eff = eff; e.dead = dead; e.depth = dmax;
  e.cost = eff + (dead + 3) / 4 + dmax;
  int matches = popc32(~(w[t0] ^ t.tt[0]) & all) + popc32(~(w[t1] ^ t.tt[1]) & all);
  e.fit = (double)matches / (double)(2 * nrows) - 0.02 * eff - 0.005 * dmax;
  return e;
}

// ---------------------------------------------------------------- P2 evaluation
struct Ev2 { double fit; int cost, ncomp, depth; bool correct; double frac; };

static Ev2 eval_p2(const Genome& g, const T2& t) {
  const int N = t.N;
  const int nrows = 1 << N, nw = (nrows + 63) / 64;
  u64 w[MAXW2][MAXROWW];
  int dep[MAXW2];
  for (int i = 0; i < N; ++i) {
    for (int z = 0; z < nw; ++z) w[i][z] = g_p2init[N][i][z];
    dep[i] = 0;
  }
  int len = g.len; if (len > MAXG2) len = MAXG2;
  for (int k = 0; k < len; ++k) {
    u16 c = g.cod[k];
    int i = (c & 15) % N, j = ((c >> 4) & 15) % N;
    if (i == j) continue;
    if (i > j) std::swap(i, j);
    u64 hi[MAXROWW], lo[MAXROWW];
    for (int z = 0; z < nw; ++z) { hi[z] = w[i][z] | w[j][z]; lo[z] = w[i][z] & w[j][z]; }
    for (int z = 0; z < nw; ++z) { w[i][z] = lo[z]; w[j][z] = hi[z]; }
    int d = std::max(dep[i], dep[j]) + 1;
    dep[i] = d; dep[j] = d;
  }
  u64 viol[MAXROWW];
  for (int z = 0; z < nw; ++z) viol[z] = 0;
  for (int k = 0; k + 1 < N; ++k)
    for (int z = 0; z < nw; ++z) viol[z] |= (w[k][z] & ~w[k + 1][z]);
  int bad = 0;
  for (int z = 0; z < nw; ++z) bad += popc64(viol[z]);
  int dmax = 0;
  for (int i = 0; i < N; ++i) if (dep[i] > dmax) dmax = dep[i];
  Ev2 e;
  e.ncomp = len;
  e.depth = dmax;
  e.cost = len + dmax;
  e.frac = 1.0 - (double)bad / (double)nrows;
  e.correct = (bad == 0);
  e.fit = e.frac - 0.01 * len - 0.005 * dmax;
  return e;
}

// ---------------------------------------------------------------- genome ops
static inline void random_genome(Genome& g, int arena, int n, int maxlen, Rng& rng) {
  g.len = (u8)(2 + rng.below((u32)(maxlen - 2)));
  for (int k = 0; k < g.len; ++k) {
    if (arena == 1) {
      int avail = n + 2 + k;
      g.cod[k] = (u16)(rng.below(5) | (rng.below((u32)avail) << 3) | (rng.below((u32)avail) << 8));
    } else {
      g.cod[k] = (u16)(rng.below(16) | (rng.below(16) << 4));
    }
  }
  if (arena == 1) {
    g.tap[0] = (u8)(n + 2 + rng.below((u32)g.len));
    g.tap[1] = (u8)(n + 2 + rng.below((u32)g.len));
  } else { g.tap[0] = g.tap[1] = 0; }
}

static void mutate(Genome& g, int arena, int n, int maxlen, Rng& rng, double pbit) {
  int nmoves = 1 + (rng.coin(0.45) ? 1 : 0) + (rng.coin(0.15) ? 1 : 0);
  for (int mv = 0; mv < nmoves; ++mv) {
    double r = rng.real();
    if (r < 0.42) {                                     // bit flip: the discrete cliff mechanism
      if (g.len == 0) continue;
      int k = rng.below(g.len);
      int nbits = (arena == 1) ? 13 : 8;
      if (!rng.coin(pbit * 16.0 / (double)nbits)) continue;   // per-organism flip probability
      g.cod[k] ^= (u16)(1u << rng.below((u32)nbits));
      if (arena == 1 && (g.cod[k] & 7) > 4) g.cod[k] = (u16)((g.cod[k] & ~7) | rng.below(5));
    } else if (r < 0.55) {                              // insert codon
      if (g.len >= maxlen) continue;
      int k = rng.below((u32)g.len + 1);
      for (int t = g.len; t > k; --t) g.cod[t] = g.cod[t - 1];
      g.len++;
      g.cod[k] = (arena == 1)
        ? (u16)(rng.below(5) | (rng.below((u32)(n + 2 + k)) << 3) | (rng.below((u32)(n + 2 + k)) << 8))
        : (u16)(rng.below(16) | (rng.below(16) << 4));
    } else if (r < 0.68) {                              // delete codon
      if (g.len <= 2) continue;
      int k = rng.below(g.len);
      for (int t = k; t + 1 < g.len; ++t) g.cod[t] = g.cod[t + 1];
      g.len--;
    } else if (r < 0.80) {                              // swap codons
      if (g.len < 2) continue;
      std::swap(g.cod[rng.below(g.len)], g.cod[rng.below(g.len)]);
    } else if (r < 0.92) {                              // retarget operand
      if (g.len == 0) continue;
      int k = rng.below(g.len);
      if (arena == 1) {
        int avail = n + 2 + k;
        if (rng.coin(0.5)) g.cod[k] = (u16)((g.cod[k] & ~(31u << 3)) | ((rng.below((u32)avail) & 31u) << 3));
        else g.cod[k] = (u16)((g.cod[k] & ~(31u << 8)) | ((rng.below((u32)avail) & 31u) << 8));
      } else {
        int bit = rng.coin(0.5) ? 0 : 4;
        g.cod[k] = (u16)((g.cod[k] & ~(15u << bit)) | ((rng.below((u32)N_WIRES) & 15u) << bit));
      }
    } else {                                            // retarget output tap (P1)
      if (arena != 1) continue;
      g.tap[rng.below(2)] = (u8)rng.below((u32)(n + 2 + g.len));
    }
  }
}

// ---------------------------------------------------------------- eval dispatch
struct FitCost { double fit; int cost; bool correct; int units; };

static inline FitCost eval_any(const Genome& g, int arena, int inst) {
  FitCost fc;
  if (arena == 1) { Ev1 e = eval_p1(g, g_t1[inst]); fc = {e.fit, e.cost, e.correct, e.eff}; }
  else            { Ev2 e = eval_p2(g, g_t2[inst]); fc = {e.fit, e.cost, e.correct, e.ncomp}; }
  return fc;
}

// ---------------------------------------------------------------- motifs
struct Motif { u64 key; u16 c[4]; int count; double fitsum; };

static inline u64 motif_key(const Genome& g, int k) {
  u64 key = 1469598103934665603ull;
  for (int i = 0; i < 4; ++i) key = (key * 0x100000001B3ull) ^ (u64)(g.cod[k + i] & 0x1FFF);
  return key;
}

struct ColonyCfg {
  int arena = 1;
  int islands = 24, pop = 608;
  int mode = 0;        // 0 eco, 1 trunc (flat ES)
  int atp = 1, meme = 1, ring = 1, niche = 1, hill = 4;
  int T = 36;
  double theta = 1.0;
  double pbit = 0.047;
};

struct Best {
  double fit = -1e9;
  Genome g{};
  int units = 0, cost = 0;
  bool correct = false;
  int evals_to_solve = -1;
  // minimal-cost correct solution
  int solved_units = 9999;
  Genome solved_g{};
  bool have_solved = false;
};

struct RunOut {
  long long evals = 0, starved = 0, births = 0, memes_offered = 0, memes_accepted = 0;
  double meme_sigma = 0.0, speciation = 0.0, wall = 0.0, mean_cost = 0.0;
  int gens = 0;
  std::vector<Best> best;
  std::vector<Motif> motifs;
  std::vector<Genome> museum;
};

static void distill(const std::vector<Genome>& elites, std::unordered_map<u64, Motif>& hist) {
  for (const Genome& g : elites) {
    if (g.len < 4) continue;
    for (int k = 0; k + 3 < g.len; ++k) {
      u64 key = motif_key(g, k);
      auto it = hist.find(key);
      if (it == hist.end()) {
        Motif m; m.key = key; m.count = 1; m.fitsum = 0.0;
        memcpy(m.c, &g.cod[k], 4 * sizeof(u16));
        hist.emplace(key, m);
      } else it->second.count++;
    }
  }
}

static void build_museum(RunOut& out, const std::vector<std::vector<Genome>>& cur,
                         const std::vector<std::vector<double>>& fit, int per_island) {
  out.museum.clear();
  int I = (int)cur.size();
  for (int ii = 0; ii < I; ++ii) {
    int P = (int)cur[ii].size();
    std::vector<int> idx(P);
    for (int j = 0; j < P; ++j) idx[j] = j;
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return fit[ii][a] > fit[ii][b]; });
    for (int s = 0; s < per_island && s < P; ++s) out.museum.push_back(cur[ii][idx[s]]);
  }
}

static void refresh_motifs(RunOut& out, const std::vector<std::vector<Genome>>& cur,
                           const std::vector<std::vector<double>>& fit, int nel_frac) {
  std::unordered_map<u64, Motif> hist;
  int I = (int)cur.size();
  for (int ii = 0; ii < I; ++ii) {
    int P = (int)cur[ii].size();
    std::vector<int> idx(P);
    for (int j = 0; j < P; ++j) idx[j] = j;
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return fit[ii][a] > fit[ii][b]; });
    int nel = std::max(2, P / nel_frac);
    std::vector<Genome> elites;
    for (int s = 0; s < nel; ++s) elites.push_back(cur[ii][idx[s]]);
    distill(elites, hist);
  }
  out.motifs.clear();
  for (auto& kv : hist) out.motifs.push_back(kv.second);
  std::sort(out.motifs.begin(), out.motifs.end(),
            [](const Motif& a, const Motif& b) { return a.count > b.count; });
  if (out.motifs.size() > 64) out.motifs.resize(64);
}

// ---------------------------------------------------------------- main loop
static RunOut run_colony(const ColonyCfg& cfg, const std::vector<int>& insts, long long budget,
                         u64 seed, double wallclock, const char* savepath, const char* loadpath) {
  const int I = cfg.islands, P = cfg.pop, nt = (int)insts.size();
  Rng rng(seed);
  if (cfg.arena == 2) {
    int mx = 8;
    for (int i : insts) mx = std::max(mx, g_t2[i].N);
    N_WIRES = mx;
  }
  const int n0 = (cfg.arena == 1) ? g_t1[insts[0]].n : 0;
  const int maxlen = (cfg.arena == 1) ? MAXG1 : MAXG2;

  std::vector<std::vector<Genome>> cur(I, std::vector<Genome>(P));
  std::vector<Genome> champ_g(I);
  std::vector<std::vector<double>> fit(I, std::vector<double>(P, 0.0));
  std::vector<std::vector<int>> cost(I, std::vector<int>(P, 0));

  RunOut out;
  out.best.resize(nt);

  if (loadpath) {
    FILE* f = fopen(loadpath, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", loadpath); exit(2); }
    for (int ii = 0; ii < I; ++ii)
      if (fread(cur[ii].data(), sizeof(Genome), P, f) != (size_t)P) { fprintf(stderr, "short read\n"); exit(2); }
    fclose(f);
    for (int ii = 0; ii < I; ++ii) champ_g[ii] = cur[ii][0];
  } else {
    for (int ii = 0; ii < I; ++ii) {
      for (int j = 0; j < P; ++j) random_genome(cur[ii][j], cfg.arena, n0, maxlen, rng);
      champ_g[ii] = cur[ii][0];
    }
  }

  struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
  double sigma = 0.01;
  long long gen = 0;
  std::vector<Genome> next(P);
  int nrows_inst = 0;
  (void)nrows_inst;

  while (out.evals < budget) {
    ++gen;
    for (int ii = 0; ii < I; ++ii) {
      int base = (cfg.niche && I > 1) ? (ii % nt) : (int)((gen + ii) % nt);
      for (int j = 0; j < P; ++j) {
        int inst = (cfg.niche && I > 1) ? base : (int)((base + (long long)j) % nt);  // index INTO insts
        int tgt = insts[inst];                                                     // target index
        FitCost fc = eval_any(cur[ii][j], cfg.arena, tgt);
        out.evals++;
        // ---- ATP-funded local repair: surplus ticks buy improving mutation attempts.
        // Colony: attempts <= (T - cost)/2 (bloated / parasitic code cannot afford repair).
        // Flat ES: fixed allowance (no ATP economy).
        int attempts = 0;
        if (cfg.hill > 0) {
          if (cfg.atp) attempts = std::max(0, (cfg.T - fc.cost) / 2);
          else attempts = cfg.hill;
          if (attempts > cfg.hill) attempts = cfg.hill;
        }
        for (int a2 = 0; a2 < attempts; ++a2) {
          Genome trial = cur[ii][j];
          mutate(trial, cfg.arena, n0, maxlen, rng, cfg.pbit);
          FitCost f2 = eval_any(trial, cfg.arena, tgt);
          out.evals++;
          if (f2.fit > fc.fit + 1e-9) {
            cur[ii][j] = trial; fc = f2;
            if (cfg.atp) {
              int left = std::max(0, (cfg.T - fc.cost) / 2);
              if (left < attempts - a2 - 1) attempts = a2 + 1 + left;
            }
          }
        }
        fit[ii][j] = fc.fit;
        cost[ii][j] = fc.cost;
        Best& b = out.best[inst];
        if (fc.fit > b.fit) { b.fit = fc.fit; b.g = cur[ii][j]; b.units = fc.units; b.cost = fc.cost; b.correct = fc.correct; }
        if (fc.correct) {
          if (getenv("S9_TRACE")) {
            FitCost rc = eval_any(cur[ii][j], cfg.arena, tgt);
            fprintf(stderr, "TRACE solve gen=%lld tgt=%d eff=%d recheck_correct=%d fit=%.6f len=%d\n",
                    gen, tgt, fc.units, (int)rc.correct, rc.fit, (int)cur[ii][j].len);
          }
          if (!b.have_solved || fc.units < b.solved_units) {
            b.have_solved = true; b.solved_units = fc.units; b.solved_g = cur[ii][j];
            b.evals_to_solve = (int)out.evals;
          }
        }
      }
    }
    // ---- selection / births / starvation
    for (int ii = 0; ii < I; ++ii) {
      if (cfg.mode == 1) {
        std::vector<int> ord(P);
        for (int j = 0; j < P; ++j) ord[j] = j;
        std::sort(ord.begin(), ord.end(), [&](int a, int b) { return fit[ii][a] > fit[ii][b]; });
        int npar = std::max(4, P / 50);
        champ_g[ii] = cur[ii][ord[0]];
        int ni = 0;
        for (int s = 0; s < npar && ni < P; ++s) {
          next[ni++] = cur[ii][ord[s]];
          int kids = P / npar;
          for (int c = 0; c < kids && ni < P; ++c) {
            Genome g = cur[ii][ord[s]];
            mutate(g, cfg.arena, n0, maxlen, rng, cfg.pbit);
            next[ni++] = g;
            out.births++;
          }
        }
        while (ni < P) {
          next[ni] = cur[ii][ord[rng.below((u32)npar)]];
          mutate(next[ni], cfg.arena, n0, maxlen, rng, cfg.pbit);
          out.births++; ni++;
        }
      } else {
        std::vector<int> alive;
        alive.reserve(P);
        for (int j = 0; j < P; ++j) {
          if (cfg.atp && cost[ii][j] > cfg.T) { out.starved++; continue; }   // ATP starvation
          alive.push_back(j);
        }
        if (alive.empty()) { for (int j = 0; j < P; ++j) alive.push_back(j); }
        std::sort(alive.begin(), alive.end(), [&](int a, int b) { return fit[ii][a] > fit[ii][b]; });
        champ_g[ii] = cur[ii][alive[0]];
        int npar = std::max(4, (int)alive.size() / 4);
        int ni = 0;
        int nelite = std::max(2, P / 10);
        for (int s = 0; s < nelite && ni < P; ++s) next[ni++] = cur[ii][alive[s % alive.size()]];
        while (ni < P) {
          if (cfg.ring && I > 1 && rng.coin(0.20)) {
            int donor = (ii + 1 + (int)rng.below((u32)(I - 1))) % I;   // ring migration
            next[ni] = champ_g[donor];
            mutate(next[ni], cfg.arena, n0, maxlen, rng, cfg.pbit);
            out.births++; ni++;
            continue;
          }
          next[ni] = cur[ii][alive[rng.below((u32)npar)]];
          mutate(next[ni], cfg.arena, n0, maxlen, rng, cfg.pbit);
          out.births++; ni++;
        }
      }
      cur[ii].swap(next);
    }
    // ---- surprise-gated Meme64 horizontal exchange
    if (cfg.meme && (gen % 2 == 1)) {
      for (int ii = 0; ii < I; ++ii) {
        for (int j = 0; j < P; ++j) {
          if (!rng.coin(0.01)) continue;
          out.memes_offered++;
          int inst = (int)((gen + j) % nt);
          int tgt = insts[inst];
          int dj = (ii + 1) % I;
          const Genome& donor = champ_g[dj];
          if (donor.len < 4 || cur[ii][j].len < 4) continue;
          Genome trial = cur[ii][j];
          int blk = (int)rng.below((u32)(donor.len - 3));
          int at = (int)rng.below((u32)(trial.len - 3));
          for (int c = 0; c < 4; ++c) trial.cod[at + c] = donor.cod[blk + c];
          FitCost before = eval_any(cur[ii][j], cfg.arena, tgt); out.evals++;
          FitCost after = eval_any(trial, cfg.arena, tgt); out.evals++;
          double d = after.fit - before.fit;
          if (d > cfg.theta * sigma && after.cost <= cfg.T + 8) {    // surprise gate + ATP affordability
            cur[ii][j] = trial;
            out.memes_accepted++;
            fit[ii][j] = after.fit;
            cost[ii][j] = after.cost;
          } else {
            sigma = 0.98 * sigma + 0.02 * std::fabs(d);              // neutral-drift expectation
          }
        }
      }
      out.meme_sigma = sigma;
    }
    if (gen % 5 == 0) {
      double cs = 0; long long cn = 0;
      for (int ii = 0; ii < I; ++ii) for (int j = 0; j < P; ++j) { cs += cost[ii][j]; cn++; }
      out.mean_cost = cn ? cs / (double)cn : 0.0;
      refresh_motifs(out, cur, fit, 20);
    }
    if (gen % 10 == 0 && I > 1) {
      double sum = 0.0; int cnt = 0;
      for (int a = 0; a < I; ++a) for (int b = a + 1; b < I; ++b) {
        const Genome& x = champ_g[a];
        const Genome& y = champ_g[b];
        int L = std::min((int)x.len, (int)y.len);
        int d = std::abs((int)x.len - (int)y.len);
        for (int k = 0; k < L; ++k) d += popc32((u32)(x.cod[k] ^ y.cod[k]));
        sum += (double)d / (double)(16 * std::max<int>(1, std::max((int)x.len, (int)y.len)));
        cnt++;
      }
      out.speciation = cnt ? sum / cnt : 0.0;
    }
    out.gens = (int)gen;
    if (wallclock > 0) {
      struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
      double el = (t1.tv_sec - t0.tv_sec) + 1e-9 * (t1.tv_nsec - t0.tv_nsec);
      if (el >= wallclock) { out.wall = el; break; }
    }
  }
  struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
  out.wall = (t1.tv_sec - t0.tv_sec) + 1e-9 * (t1.tv_nsec - t0.tv_nsec);

  if (savepath) {
    FILE* f = fopen(savepath, "wb");
    if (f) {
      for (int ii = 0; ii < I; ++ii) fwrite(cur[ii].data(), sizeof(Genome), P, f);
      fclose(f);
    }
  }
  refresh_motifs(out, cur, fit, 20);
  build_museum(out, cur, fit, 4);
  return out;
}

// ---------------------------------------------------------------- cli helpers
static const char* arg(int argc, char** argv, const char* k, const char* def) {
  for (int i = 2; i + 1 < argc; ++i) if (!strcmp(argv[i], k)) return argv[i + 1];
  return def;
}

static void load_targets(const char* path) {
  FILE* f = fopen(path, "r");
  if (!f) { fprintf(stderr, "no targets %s\n", path); exit(2); }
  char line[256];
  while (fgets(line, sizeof line, f)) {
    char kind[8], id[48], tk[24];
    if (line[0] == 'P' && line[1] == '1') {
      T1 t; int gb, rg; unsigned tt0, tt1;
      if (sscanf(line, "%7s %47s %d %d %d %d %x %x %23s", kind, id, &t.n, &t.m, &gb, &rg, &tt0, &tt1, tk) == 9) {
        snprintf(t.id, sizeof t.id, "%s", id);
        snprintf(t.kind, sizeof t.kind, "%s", tk);
        t.gbudget = gb; t.refgates = rg; t.tt[0] = tt0; t.tt[1] = tt1;
        g_t1.push_back(t);
      }
    } else if (line[0] == 'P' && line[1] == '2') {
      T2 t; int N, cb;
      if (sscanf(line, "%7s %47s %d %d", kind, id, &N, &cb) == 4) {
        snprintf(t.id, sizeof t.id, "%s", id);
        t.N = N; t.cbudget = cb;
        g_t2.push_back(t);
      }
    }
  }
  fclose(f);
}

static int find_inst1(const char* id) {
  for (size_t i = 0; i < g_t1.size(); ++i) if (!strcmp(g_t1[i].id, id)) return (int)i;
  return -1;
}
static int find_inst2(const char* id) {
  for (size_t i = 0; i < g_t2.size(); ++i) if (!strcmp(g_t2[i].id, id)) return (int)i;
  return -1;
}

int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: algo_hinge run|parity --targets F ...\n"); return 1; }
  std::string mode = argv[1];
  init_masks();
  load_targets(arg(argc, argv, "--targets", "targets.tgt"));

  if (mode == "parity") {
    int arena = atoi(arg(argc, argv, "--arena", "1"));
    const char* gs = arg(argc, argv, "--genome", "");
    const char* id = arg(argc, argv, "--inst", "");
    int vals[64]; int nv = 0;
    const char* p = gs;
    while (*p && nv < 64) { vals[nv++] = (int)strtol(p, (char**)&p, 10); if (*p == ',') ++p; else break; }
    Genome g; memset(&g, 0, sizeof g);
    if (arena == 1) {
      int i = find_inst1(id); if (i < 0) { fprintf(stderr, "no inst\n"); return 2; }
      g.len = (u8)vals[0]; g.tap[0] = (u8)vals[1]; g.tap[1] = (u8)vals[2];
      for (int k = 0; k < g.len && k < MAXCOD; ++k) g.cod[k] = (u16)vals[3 + k];
      Ev1 e = eval_p1(g, g_t1[i]);
      printf("{\"fit\":%.9f,\"cost\":%d,\"eff\":%d,\"depth\":%d,\"correct\":%s,\"out0\":%u,\"out1\":%u,\"tt0\":%u,\"tt1\":%u}\n",
             e.fit, e.cost, e.eff, e.depth, e.correct ? "true" : "false", e.out[0], e.out[1], g_t1[i].tt[0], g_t1[i].tt[1]);
    } else {
      int i = find_inst2(id); if (i < 0) { fprintf(stderr, "no inst\n"); return 2; }
      g.len = (u8)vals[0];
      for (int k = 0; k < g.len && k < MAXCOD; ++k) g.cod[k] = (u16)vals[1 + k];
      Ev2 e = eval_p2(g, g_t2[i]);
      printf("{\"fit\":%.9f,\"cost\":%d,\"ncomp\":%d,\"depth\":%d,\"correct\":%s,\"frac\":%.9f}\n",
             e.fit, e.cost, e.ncomp, e.depth, e.correct ? "true" : "false", e.frac);
    }
    return 0;
  }

  ColonyCfg cfg;
  cfg.arena = atoi(arg(argc, argv, "--arena", "1"));
  cfg.islands = atoi(arg(argc, argv, "--islands", "24"));
  cfg.pop = atoi(arg(argc, argv, "--pop", "608"));
  cfg.mode = atoi(arg(argc, argv, "--mode", "0"));
  cfg.atp = atoi(arg(argc, argv, "--atp", "1"));
  cfg.meme = atoi(arg(argc, argv, "--meme", "1"));
  cfg.ring = atoi(arg(argc, argv, "--ring", "1"));
  cfg.niche = atoi(arg(argc, argv, "--niche", "1"));
  cfg.hill = atoi(arg(argc, argv, "--hill", "4"));
  cfg.T = atoi(arg(argc, argv, "--T", "36"));
  cfg.theta = atof(arg(argc, argv, "--theta", "1.0"));
  cfg.pbit = atof(arg(argc, argv, "--pbit", "0.047"));
  long long budget = atoll(arg(argc, argv, "--budget", "200000"));
  u64 seed = strtoull(arg(argc, argv, "--seed", "1"), nullptr, 10);
  double wall = atof(arg(argc, argv, "--wallclock", "0"));
  const char* save = arg(argc, argv, "--save", nullptr);
  const char* load = arg(argc, argv, "--load", nullptr);
  const char* outpath = arg(argc, argv, "--out", "out.json");
  const char* insts_s = arg(argc, argv, "--instances", "");

  std::vector<int> insts;
  {
    std::string s(insts_s);
    size_t pos = 0;
    while (pos < s.size()) {
      size_t c = s.find(',', pos);
      std::string one = s.substr(pos, c == std::string::npos ? std::string::npos : c - pos);
      int idx = (cfg.arena == 1) ? find_inst1(one.c_str()) : find_inst2(one.c_str());
      if (idx < 0) { fprintf(stderr, "unknown instance %s\n", one.c_str()); return 2; }
      insts.push_back(idx);
      if (c == std::string::npos) break;
      pos = c + 1;
    }
  }
  if (insts.empty()) { fprintf(stderr, "no instances\n"); return 2; }

  RunOut out = run_colony(cfg, insts, budget, seed, wall, save, load);

  FILE* f = fopen(outpath, "w");
  if (!f) { fprintf(stderr, "cannot write %s\n", outpath); return 2; }
  fprintf(f, "{\"arm\":\"%s\",\"arena\":%d,\"seed\":%llu,\"evals\":%lld,\"gens\":%d,\"wall\":%.3f,\n",
          cfg.mode == 1 ? "B2_flat_es" : "A_colony", cfg.arena, (unsigned long long)seed, out.evals, out.gens, out.wall);
  fprintf(f, "\"mech\":{\"starved\":%lld,\"births\":%lld,\"meme_offered\":%lld,\"meme_accepted\":%lld,"
             "\"meme_sigma\":%.6f,\"speciation\":%.5f,\"mean_cost\":%.2f},\n",
          out.starved, out.births, out.memes_offered, out.memes_accepted, out.meme_sigma, out.speciation, out.mean_cost);
  fprintf(f, "\"instances\":{");
  for (int q = 0; q < (int)insts.size(); ++q) {
    int idx = insts[q];
    const char* id = (cfg.arena == 1) ? g_t1[idx].id : g_t2[idx].id;
    int gb = (cfg.arena == 1) ? g_t1[idx].gbudget : g_t2[idx].cbudget;
    const Best& b = out.best[q];
    const Genome& sg = b.have_solved ? b.solved_g : b.g;
    int units = b.have_solved ? b.solved_units : b.units;
    bool recheck = false;
    if (b.have_solved) {
      if (cfg.arena == 1) recheck = eval_p1(sg, g_t1[idx]).correct; else recheck = eval_p2(sg, g_t2[idx]).correct;
    }
    bool solved = b.have_solved && units <= gb && recheck;
    fprintf(f, "%s\"%s\":{\"best_fit\":%.9f,\"correct\":%s,\"units\":%d,\"cost\":%d,\"budget\":%d,"
               "\"solved\":%s,\"recheck\":%s,\"evals_to_solve\":%d,\"genome\":[%d,%d,%d",
            q ? "," : "", id, b.fit, b.correct ? "true" : "false", units, b.cost, gb,
            solved ? "true" : "false", recheck ? "true" : "false", b.evals_to_solve, sg.len, sg.tap[0], sg.tap[1]);
    for (int k = 0; k < sg.len; ++k) fprintf(f, ",%d", sg.cod[k]);
    fprintf(f, "]}");
  }
  fprintf(f, "},\"motif_count\":%d,\"motifs\":[", (int)out.motifs.size());
  for (size_t i = 0; i < out.motifs.size(); ++i) {
    fprintf(f, "%s{\"count\":%d,\"c\":[%d,%d,%d,%d]}", i ? "," : "", out.motifs[i].count,
            out.motifs[i].c[0], out.motifs[i].c[1], out.motifs[i].c[2], out.motifs[i].c[3]);
  }
  fprintf(f, "],\"museum\":[");
  for (size_t i = 0; i < out.museum.size(); ++i) {
    const Genome& g = out.museum[i];
    fprintf(f, "%s[", i ? "," : "");
    for (int k = 0; k < g.len; ++k) fprintf(f, "%s%d", k ? "," : "", g.cod[k]);
    fprintf(f, "]");
  }
  fprintf(f, "]}\n");
  fclose(f);
  return 0;
}
