// Thronglet Crucible — Rung 1 ("The Mute Test" + Energy-Conserving Ecology)
// Bit-exact C++17 CPU Reference & Fair-Controls Falsifier (identical physics to 2-IPU GC-C2!)
//
// Builds with: g++ -O3 -std=c++17 -march=native -o rung1_cpu rung1_cpu.cpp -lm
// Usage: ./rung1_cpu [--seed 20261206] [--gens 500] [--out rung1_cpu_results.json] [--pivot 0]

#include "rung1_spec.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace thronglet;

struct SimState {
    std::vector<uint32_t> genomes;   // [N_TILES * W_PER_TILE * GENOME_U32]
    std::vector<uint32_t> energy;    // [N_TILES * W_PER_TILE]
    std::vector<uint32_t> chemostat; // [N_TILES]
    std::vector<uint32_t> mem;       // [N_TILES * W_PER_TILE]
    std::vector<uint32_t> gen_score; // [N_TILES * W_PER_TILE] (solves this gen)

    SimState()
        : genomes(N_TILES * W_PER_TILE * GENOME_U32, 0u),
          energy(N_TILES * W_PER_TILE, INIT_ORG_E),
          chemostat(N_TILES, INIT_CHEMO_E),
          mem(N_TILES * W_PER_TILE, 0u),
          gen_score(N_TILES * W_PER_TILE, 0u) {}

    void init(uint32_t seed) {
        for (uint32_t t = 0u; t < N_TILES; ++t) {
            chemostat[t] = INIT_CHEMO_E;
            for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
                uint32_t idx = t * W_PER_TILE + w;
                energy[idx] = INIT_ORG_E;
                mem[idx] = 0u;
                gen_score[idx] = 0u;
                init_genome(&genomes[idx * GENOME_U32], seed, t, w);
            }
        }
    }

    uint64_t check_energy_drift() const {
        uint64_t total = 0ULL;
        uint64_t max_tile_drift = 0ULL;
        for (uint32_t t = 0u; t < N_TILES; ++t) {
            uint64_t tsum = chemostat[t];
            for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
                tsum += energy[t * W_PER_TILE + w];
            }
            uint64_t td = (tsum >= TILE_E0) ? (tsum - TILE_E0) : (TILE_E0 - tsum);
            if (td > max_tile_drift) max_tile_drift = td;
            total += tsum;
        }
        uint64_t gd = (total >= CHIP_E0) ? (total - CHIP_E0) : (CHIP_E0 - total);
        return std::max(gd, max_tile_drift);
    }

    uint64_t compute_digest() const {
        uint64_t h = 1469598103934665603ULL;
        for (uint32_t t = 0u; t < N_TILES; ++t) {
            h = fnv1a_u32(h, chemostat[t]);
            for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
                uint32_t idx = t * W_PER_TILE + w;
                h = fnv1a_u32(h, energy[idx]);
                for (uint32_t k = 0u; k < GENOME_U32; ++k) {
                    h = fnv1a_u32(h, genomes[idx * GENOME_U32 + k]);
                }
            }
        }
        return h;
    }
};

struct EvalResult {
    double solve_rate = 0.0;
    double mi_raw_bits = 0.0;
    double mi_mm_bits = 0.0;      // Pooled global Miller-Madow MI across all tiles
    double mi_cond_tile_bits = 0.0; // Mean within-tile conditional Miller-Madow MI (avoids multi-dialect Simpson's paradox!)
    double mi_null_max_bits = 0.0;// max over 200 shuffled nulls
    double mi_p_value = 1.0;
    double chirp_entropy_bits = 0.0;
    double mean_chirp_popc = 0.0;
    uint64_t total_trials = 0ULL;
    uint64_t total_solves = 0ULL;
    uint64_t max_drift = 0ULL;
    uint64_t joint[4][16] = {{0}};
};

static double compute_single_mm_mi(const uint64_t joint[4][16]) {
    uint64_t N = 0ULL, px[4] = {0}, py[16] = {0};
    uint32_t k_nz = 0u;
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 16; ++y) {
            N += joint[x][y]; px[x] += joint[x][y]; py[y] += joint[x][y];
            if (joint[x][y] > 0ULL) ++k_nz;
        }
    if (N == 0ULL) return 0.0;
    double invN = 1.0 / (double)N;
    double mi = 0.0;
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 16; ++y)
            if (joint[x][y] > 0ULL) {
                double pxy = (double)joint[x][y] * invN;
                mi += pxy * std::log2(pxy / (((double)px[x] * invN) * ((double)py[y] * invN)));
            }
    uint32_t kx = 0u, ky = 0u;
    for (int x = 0; x < 4; ++x) if (px[x] > 0ULL) ++kx;
    for (int y = 0; y < 16; ++y) if (py[y] > 0ULL) ++ky;
    double dof = (double)((int)k_nz - (int)kx - (int)ky + 1);
    double mm_bias = (dof > 0.0) ? (dof / (2.0 * (double)N * std::log(2.0))) : 0.0;
    return std::max(0.0, mi - mm_bias);
}

static void compute_mi_stats(const uint64_t joint[4][16], EvalResult &res, uint32_t null_seed) {
    uint64_t N = 0ULL;
    uint64_t px[4] = {0}, py[16] = {0};
    uint32_t k_nz = 0u;
    for (int x = 0; x < 4; ++x) {
        for (int y = 0; y < 16; ++y) {
            N += joint[x][y];
            px[x] += joint[x][y];
            py[y] += joint[x][y];
            if (joint[x][y] > 0ULL) ++k_nz;
        }
    }
    if (N == 0ULL) return;
    double invN = 1.0 / (double)N;
    double mi = 0.0, hy = 0.0;
    for (int y = 0; y < 16; ++y) {
        if (py[y] > 0ULL) {
            double p = (double)py[y] * invN;
            hy -= p * std::log2(p);
        }
    }
    for (int x = 0; x < 4; ++x) {
        for (int y = 0; y < 16; ++y) {
            if (joint[x][y] > 0ULL) {
                double pxy = (double)joint[x][y] * invN;
                double p_x = (double)px[x] * invN;
                double p_y = (double)py[y] * invN;
                mi += pxy * std::log2(pxy / (p_x * p_y));
            }
        }
    }
    // Miller-Madow correction for empirical discrete MI: (K_nz - K_x - K_y + 1) / (2 * N * ln 2)
    uint32_t kx = 0u, ky = 0u;
    for (int x = 0; x < 4; ++x) if (px[x] > 0ULL) ++kx;
    for (int y = 0; y < 16; ++y) if (py[y] > 0ULL) ++ky;
    double dof = (double)((int)k_nz - (int)kx - (int)ky + 1);
    double mm_bias = (dof > 0.0) ? (dof / (2.0 * (double)N * std::log(2.0))) : 0.0;

    res.mi_raw_bits = mi;
    res.mi_mm_bits  = std::max(0.0, mi - mm_bias);
    res.chirp_entropy_bits = hy;

    // Shuffled marginal-preserving null test (200 Monte-Carlo draws of size 4096)
    constexpr uint32_t SAMPLE_N = 4096u;
    std::vector<uint8_t> xs(SAMPLE_N), ys(SAMPLE_N);
    // Reconstruct marginal CDFs
    uint32_t st = mix32(null_seed ^ 0xdeadbeefu);
    for (uint32_t i = 0u; i < SAMPLE_N; ++i) {
        st = mix32(st + 0x9e3779b9u);
        uint64_t rx = ((uint64_t)st * N) >> 32;
        uint64_t acc = 0ULL;
        uint8_t xv = 3u;
        for (uint8_t x = 0; x < 4; ++x) { acc += px[x]; if (rx < acc) { xv = x; break; } }
        xs[i] = xv;

        st = mix32(st + 0x7f4a7c15u);
        uint64_t ry = ((uint64_t)st * N) >> 32;
        acc = 0ULL;
        uint8_t yv = 15u;
        for (uint8_t y = 0; y < 16; ++y) { acc += py[y]; if (ry < acc) { yv = y; break; } }
        ys[i] = yv;
    }
    uint32_t ge_cnt = 0u;
    double max_null = 0.0;
    constexpr uint32_t N_PERM = 200u;
    for (uint32_t p = 0u; p < N_PERM; ++p) {
        uint64_t nj[4][16] = {{0}};
        uint64_t npx[4] = {0}, npy[16] = {0};
        for (uint32_t i = 0u; i < SAMPLE_N; ++i) {
            st = mix32(st + 1u);
            uint32_t j = st & (SAMPLE_N - 1u);
            uint8_t x = xs[i], y = ys[j];
            nj[x][y]++; npx[x]++; npy[y]++;
        }
        double nmi = 0.0;
        double invS = 1.0 / (double)SAMPLE_N;
        for (int x = 0; x < 4; ++x)
            for (int y = 0; y < 16; ++y)
                if (nj[x][y] > 0ULL) {
                    double pxy = (double)nj[x][y] * invS;
                    nmi += pxy * std::log2(pxy / (((double)npx[x] * invS) * ((double)npy[y] * invS)));
                }
        if (nmi > max_null) max_null = nmi;
        if (nmi >= res.mi_mm_bits) ++ge_cnt;
    }
    res.mi_null_max_bits = max_null;
    res.mi_p_value = (double)(ge_cnt + 1u) / (double)(N_PERM + 1u);
}

// Run one generation (TRIALS_PER_GEN trials + conserved intra-tile selection + static ring migration)
// Bit-exact match to the Colossus Mk1 Poplar C2 vertex execution!
static void step_generation(
    SimState &S, uint32_t seed, uint32_t gen,
    bool force_zero_chirp, bool random_search_only, uint32_t pivot_mode,
    uint64_t &gen_solves, uint64_t &gen_trials
) {
    std::fill(S.gen_score.begin(), S.gen_score.end(), 0u);
    std::vector<uint32_t> chirps(N_TILES * W_PER_TILE, 0u);
    gen_solves = 0ULL;
    gen_trials = 0ULL;

    for (uint32_t tr = 0u; tr < TRIALS_PER_GEN; ++tr) {
        uint32_t role_flip = tr & 1u; // Bi-directional role swapping (arXiv:2611.00006)!

        // Phase 1: All Sensor tiles emit 4-bit chirps simultaneously (BSP compute wave 1)
        for (uint32_t t = 0u; t < N_TILES; ++t) {
            if ((t & 1u) != role_flip) continue; // this tile is Actor on this trial
            uint32_t pair_even = t & ~1u;
            for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
                uint32_t idx = t * W_PER_TILE + w;
                uint32_t Z, M, obsA;
                gen_vault_trial(seed, pair_even, w, gen, tr, Z, M, obsA);
                uint32_t mA = eval_sensor(&S.genomes[idx * GENOME_U32], obsA, 0u, S.mem[idx]);
                if (force_zero_chirp) mA = 0u;
                chirps[idx] = mA;
                // Strictly conserved intra-tile metabolic & chirp cost
                uint32_t cost = BASAL_COST + popc4(mA);
                transfer_org_to_chemo(S.energy[idx], S.chemostat[t], cost);
            }
        }

        // Phase 2: Static 1-hop Exchange delivers mA from partner_tile(t) -> tile t (BSP Exchange)
        // Phase 3: All Actor tiles execute eval_actor and settle strictly conserved bounties!
        for (uint32_t t = 0u; t < N_TILES; ++t) {
            if ((t & 1u) == role_flip) continue; // this tile was Sensor
            uint32_t src_t = partner_tile(t);
            uint32_t pair_even = t & ~1u;
            for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
                uint32_t idxB = t * W_PER_TILE + w;
                uint32_t idxA = src_t * W_PER_TILE + w;
                uint32_t Z, M, obsA;
                gen_vault_trial(seed, pair_even, w, gen, tr, Z, M, obsA);

                uint32_t mA = chirps[idxA];
                uint32_t actB = eval_actor(&S.genomes[idxB * GENOME_U32 + ENC_CODONS], mA, M, 0u, S.mem[idxB]);
                transfer_org_to_chemo(S.energy[idxB], S.chemostat[t], BASAL_COST);

                ++gen_trials;
                if (actB == Z) {
                    ++gen_solves;
                    S.gen_score[idxA] += 1u;
                    S.gen_score[idxB] += 1u;
                    // Strictly conserved local chemostat bounties (zero cross-tile ATP race!)
                    transfer_chemo_to_org(S.chemostat[src_t], S.energy[idxA], LOCK_BOUNTY);
                    transfer_chemo_to_org(S.chemostat[t],     S.energy[idxB], LOCK_BOUNTY);
                }
            }
        }
    }

    // Phase 4: Gather 1 best genome from partner_tile(t) and 1 from ring_next_tile(t) (or cross-IPU every 16 gens)
    std::vector<uint32_t> best_genome(N_TILES * GENOME_U32, 0u);
    std::vector<uint32_t> best_score(N_TILES, 0u);
    for (uint32_t t = 0u; t < N_TILES; ++t) {
        uint32_t bw = 0u;
        uint32_t bs = 0u;
        for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
            uint32_t idx = t * W_PER_TILE + w;
            uint32_t sc = (S.gen_score[idx] << 8) + (S.energy[idx] & 0xFFu);
            if (w == 0u || sc > bs) { bs = sc; bw = w; }
        }
        best_score[t] = bs;
        std::memcpy(&best_genome[t * GENOME_U32], &S.genomes[(t * W_PER_TILE + bw) * GENOME_U32], GENOME_U32 * sizeof(uint32_t));
    }

    // Phase 5: Local tile selection & mutation (STRICTLY energy-conserving!)
    // Snapshot current tile genomes before mutating
    std::vector<uint32_t> old_genomes = S.genomes;
    for (uint32_t t = 0u; t < N_TILES; ++t) {
        if (random_search_only) {
            // Fair compute-matched Random-Search control: re-sample bottom 4 workers uniformly at random
            for (uint32_t w = 2u; w < W_PER_TILE; ++w) {
                uint32_t idx = t * W_PER_TILE + w;
                init_genome(&S.genomes[idx * GENOME_U32], seed ^ (gen * 0x9e3779b9u), t, w);
            }
            continue;
        }

        // Rank 6 local workers by generation score (descending)
        uint32_t order[W_PER_TILE] = {0u, 1u, 2u, 3u, 4u, 5u};
        uint32_t wscore[W_PER_TILE];
        for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
            uint32_t idx = t * W_PER_TILE + w;
            wscore[w] = (S.gen_score[idx] << 10) + (S.energy[idx] & 0x3FFu);
        }
        // 6-element insertion sort (tiny, deterministic, zero lib dependency)
        for (uint32_t i = 1u; i < W_PER_TILE; ++i) {
            uint32_t key = order[i];
            uint32_t ks = wscore[key];
            int j = (int)i - 1;
            while (j >= 0 && wscore[order[j]] < ks) {
                order[j + 1] = order[j];
                --j;
            }
            order[j + 1] = key;
        }

        uint32_t top0 = order[0];
        uint32_t top1 = order[1];
        uint32_t pt   = partner_tile(t);
        uint32_t rt   = ((gen & 15u) == 15u) ? cross_ipu_tile(t) : ring_next_tile(t);

        // Keep top0 & top1 intact (elitism). Replace bottom 4 workers with:
        //   order[2]: gentle mutation of top0
        //   order[3]: gentle mutation of partner tile's best (spreads shared Sensor/Actor convention!)
        //   order[4]: crossover (top0 Sensor + partner/ring best Actor) + gentle mutation
        //   order[5]: ring immigrant (or stronger mutant of top1)
        const uint32_t *g_top0 = &old_genomes[(t * W_PER_TILE + top0) * GENOME_U32];
        const uint32_t *g_top1 = &old_genomes[(t * W_PER_TILE + top1) * GENOME_U32];
        const uint32_t *g_part = &best_genome[pt * GENOME_U32];
        const uint32_t *g_ring = &best_genome[rt * GENOME_U32];

        // Choose stronger between local top0 and partner/ring for convention spread
        const uint32_t *g_dom  = (best_score[rt] > best_score[t]) ? g_ring : g_top0;
        const uint32_t *g_sync = (best_score[pt] >= best_score[t]) ? g_part : g_top0;

        uint32_t mut_base = seed ^ (gen * 0x27d4eb2du) ^ (t * 0x165667b1u);

        // order[2]: single-codon mutant of dominant local/ring elite
        mutate_genome(&S.genomes[(t * W_PER_TILE + order[2]) * GENOME_U32], g_dom, mut_base ^ 0x11111111u, 0u);

        // order[3]: adopt partner/dominant convention with light mutation (or exact copy every 4 gens to lock dialect)
        if ((gen & 3u) == 0u || pivot_mode >= 1u) {
            std::memcpy(&S.genomes[(t * W_PER_TILE + order[3]) * GENOME_U32], g_sync, GENOME_U32 * sizeof(uint32_t));
        } else {
            mutate_genome(&S.genomes[(t * W_PER_TILE + order[3]) * GENOME_U32], g_sync, mut_base ^ 0x22222222u, 0u);
        }

        // order[4]: Sensor from top0 + Actor from partner (or vice versa) + 1 mutation
        uint32_t xover[GENOME_U32];
        for (uint32_t i = 0u; i < ENC_CODONS; ++i) xover[i] = g_top0[i];
        for (uint32_t i = ENC_CODONS; i < GENOME_U32; ++i) xover[i] = g_part[i];
        mutate_genome(&S.genomes[(t * W_PER_TILE + order[4]) * GENOME_U32], xover, mut_base ^ 0x33333333u, 0u);

        // order[5]: ring immigrant or 2-codon explorer mutant of top1
        if ((mix32(mut_base ^ 0x44444444u) & 3u) == 0u) {
            mutate_genome(&S.genomes[(t * W_PER_TILE + order[5]) * GENOME_U32], g_ring, mut_base ^ 0x55555555u, 1u);
        } else {
            mutate_genome(&S.genomes[(t * W_PER_TILE + order[5]) * GENOME_U32], g_top1, mut_base ^ 0x66666666u, 1u);
        }

        // Strictly conserved energy rebalance for newly spawned dead/starved slots (<= MIN_ALIVE_E)
        for (uint32_t k = 2u; k < W_PER_TILE; ++k) {
            uint32_t idx = t * W_PER_TILE + order[k];
            if (S.energy[idx] < INIT_ORG_E) {
                transfer_chemo_to_org(S.chemostat[t], S.energy[idx], INIT_ORG_E - S.energy[idx]);
            }
            S.mem[idx] = 0u;
        }
    }
}

// Causal Evaluation Gate (does NOT mutate genomes; checks energy conservation & all 5 modes)
static EvalResult evaluate_mode(const SimState &S_in, uint32_t seed, uint32_t eval_gen, EvalMode mode) {
    SimState S = S_in; // copy so evaluation probes don't corrupt live colony
    EvalResult res;
    std::vector<uint32_t> chirps(N_TILES * W_PER_TILE, 0u);
    std::vector<uint64_t> tile_joint(N_TILES * 64u, 0ULL);
    uint64_t sum_popc = 0ULL;

    for (uint32_t tr = 0u; tr < EVAL_TRIALS; ++tr) {
        uint32_t role_flip = tr & 1u;
        for (uint32_t t = 0u; t < N_TILES; ++t) {
            if ((t & 1u) != role_flip) continue;
            uint32_t pair_even = t & ~1u;
            for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
                uint32_t idx = t * W_PER_TILE + w;
                uint32_t Z, M, obsA;
                gen_vault_trial(seed, pair_even, w, eval_gen, tr, Z, M, obsA);
                uint32_t mA = eval_sensor(&S.genomes[idx * GENOME_U32], obsA, 0u, S.mem[idx]);
                chirps[idx] = mA;
                uint32_t delivered = (mode == MODE_ZERO_MUTE) ? 0u : mA;
                res.joint[obsA][delivered]++;
                tile_joint[t * 64u + obsA * 16u + delivered]++;
                sum_popc += popc4(delivered);
                transfer_org_to_chemo(S.energy[idx], S.chemostat[t], BASAL_COST + popc4(delivered));
            }
        }

        for (uint32_t t = 0u; t < N_TILES; ++t) {
            if ((t & 1u) == role_flip) continue;
            uint32_t src_t = partner_tile(t);
            uint32_t pair_even = t & ~1u;
            for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
                uint32_t idxB = t * W_PER_TILE + w;
                uint32_t Z, M, obsA;
                gen_vault_trial(seed, pair_even, w, eval_gen, tr, Z, M, obsA);

                uint32_t mA = 0u;
                uint32_t actor_tile = t;
                if (mode == MODE_LIVE || mode == MODE_UNMUTE) {
                    mA = chirps[src_t * W_PER_TILE + w];
                } else if (mode == MODE_ZERO_MUTE) {
                    mA = 0u;
                } else if (mode == MODE_PERM_MUTE) {
                    // Marginal-preserving cross-pair permutation: exact same symbol distribution & popc!
                    uint32_t pt = perm_source_tile(src_t);
                    mA = chirps[pt * W_PER_TILE + w];
                } else if (mode == MODE_PARTNER_SWAP) {
                    // Same island, different pair's Actor decodes Sensor's real chirp!
                    mA = chirps[src_t * W_PER_TILE + w];
                    actor_tile = swap_source_tile(t);
                }

                uint32_t act_idx = actor_tile * W_PER_TILE + w;
                uint32_t actB = eval_actor(&S.genomes[act_idx * GENOME_U32 + ENC_CODONS], mA, M, 0u, S.mem[act_idx]);
                transfer_org_to_chemo(S.energy[idxB], S.chemostat[t], BASAL_COST);

                res.total_trials++;
                if (actB == Z) {
                    res.total_solves++;
                    transfer_chemo_to_org(S.chemostat[src_t], S.energy[src_t * W_PER_TILE + w], LOCK_BOUNTY);
                    transfer_chemo_to_org(S.chemostat[t],     S.energy[idxB], LOCK_BOUNTY);
                }
            }
        }
    }

    res.solve_rate = (res.total_trials > 0ULL) ? (double)res.total_solves / (double)res.total_trials : 0.0;
    res.mean_chirp_popc = (res.total_trials > 0ULL) ? (double)sum_popc / (double)res.total_trials : 0.0;
    res.max_drift = S.check_energy_drift();
    compute_mi_stats(res.joint, res, seed ^ (uint32_t)mode);
    double sum_tile_mi = 0.0;
    for (uint32_t t = 0u; t < N_TILES; ++t) {
        uint64_t tj[4][16];
        for (int x = 0; x < 4; ++x)
            for (int y = 0; y < 16; ++y)
                tj[x][y] = tile_joint[t * 64u + x * 16 + y];
        sum_tile_mi += compute_single_mm_mi(tj);
    }
    res.mi_cond_tile_bits = sum_tile_mi / (double)N_TILES;
    return res;
}

// Functional knockout epistasis L_eff (BlueSky-2 metric): replace each codon with NOP (XOR r0, r0 -> wait: MOV r0=r0 i.e. op=0 with s1=dst, s2=? Better: op=2 OR r[dst], r[dst])
// Exact no-op codon: dst=0, s1=0, s2=0, op=2 (OR r0, r0 -> r0 unchanged!)
static double measure_mean_leff(const SimState &S, uint32_t seed) {
    constexpr uint32_t SAMPLE_TILES = 128u;
    constexpr uint32_t NOP_CODON = 2u; // op=2 (OR), dst=0, s1=0, s2=0 -> r0 = r0 | r0 (no-op)
    double sum_leff = 0.0;
    uint32_t count = 0u;
    for (uint32_t s = 0u; s < SAMPLE_TILES; ++s) {
        uint32_t t = (s * 19u) % N_TILES;
        uint32_t idx = t * W_PER_TILE; // worker 0
        const uint32_t *g = &S.genomes[idx * GENOME_U32];

        // Baseline truth table across all 4 obs_A (Sensor) and all 4x4 (mA, M) (Actor)
        uint32_t base_s[4];
        for (uint32_t obs = 0u; obs < 4u; ++obs) { uint32_t m = 0u; base_s[obs] = eval_sensor(g, obs, 0u, m); }
        uint32_t base_a[16];
        for (uint32_t i = 0u; i < 16u; ++i) { uint32_t m = 0u; base_a[i] = eval_actor(g + ENC_CODONS, i & 3u, (i >> 2) & 3u, 0u, m); }

        uint32_t leff = 0u;
        uint32_t ko[GENOME_U32];
        for (uint32_t k = 0u; k < ENC_CODONS; ++k) {
            std::memcpy(ko, g, sizeof(ko));
            ko[k] = NOP_CODON;
            bool changed = false;
            for (uint32_t obs = 0u; obs < 4u; ++obs) {
                uint32_t m = 0u;
                if (eval_sensor(ko, obs, 0u, m) != base_s[obs]) { changed = true; break; }
            }
            if (changed) ++leff;
        }
        for (uint32_t k = ENC_CODONS; k < GENOME_U32; ++k) {
            std::memcpy(ko, g, sizeof(ko));
            ko[k] = NOP_CODON;
            bool changed = false;
            for (uint32_t i = 0u; i < 16u; ++i) {
                uint32_t m = 0u;
                if (eval_actor(ko + ENC_CODONS, i & 3u, (i >> 2) & 3u, 0u, m) != base_a[i]) { changed = true; break; }
            }
            if (changed) ++leff;
        }
        sum_leff += (double)leff;
        ++count;
    }
    (void)seed;
    return (count > 0u) ? (sum_leff / (double)count) : 0.0;
}

// Dialect diversity: Shannon entropy over Sensor 4-entry truth tables across all 2,432 tiles' top workers
static double measure_dialect_entropy(const SimState &S, uint32_t &unique_dialects) {
    std::vector<uint32_t> sigs;
    sigs.reserve(N_TILES);
    for (uint32_t t = 0u; t < N_TILES; ++t) {
        const uint32_t *g = &S.genomes[(t * W_PER_TILE) * GENOME_U32];
        uint32_t sig = 0u;
        for (uint32_t obs = 0u; obs < 4u; ++obs) {
            uint32_t m = 0u;
            sig |= (eval_sensor(g, obs, 0u, m) & 0xFu) << (obs * 4u);
        }
        sigs.push_back(sig);
    }
    std::sort(sigs.begin(), sigs.end());
    double H = 0.0;
    unique_dialects = 0u;
    size_t i = 0;
    while (i < sigs.size()) {
        size_t j = i + 1;
        while (j < sigs.size() && sigs[j] == sigs[i]) ++j;
        double p = (double)(j - i) / (double)sigs.size();
        H -= p * std::log2(p);
        ++unique_dialects;
        i = j;
    }
    return H;
}

int main(int argc, char **argv) {
    uint32_t seed = 20261206u;
    uint32_t gens = 500u;
    uint32_t pivot_mode = 0u;
    std::string out_path = "rung1_cpu_results.json";
    std::string dump_genomes_path = "";

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--seed" && i + 1 < argc) seed = (uint32_t)std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--gens" && i + 1 < argc) gens = (uint32_t)std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--pivot" && i + 1 < argc) pivot_mode = (uint32_t)std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--out" && i + 1 < argc) out_path = argv[++i];
        else if (a == "--dump-genomes" && i + 1 < argc) dump_genomes_path = argv[++i];
    }

    auto t0 = std::chrono::steady_clock::now();

    // 1. Main Evolved Colony
    SimState S;
    S.init(seed);
    uint64_t max_drift = S.check_energy_drift();
    double gen0_solve = 0.0, mid_solve = 0.0, final_gen_solve = 0.0;
    for (uint32_t g = 0u; g < gens; ++g) {
        uint64_t gs = 0ULL, gt = 0ULL;
        step_generation(S, seed, g, false, false, pivot_mode, gs, gt);
        double sr = (double)gs / (double)gt;
        if (g == 0u) gen0_solve = sr;
        if (g == gens / 2u) mid_solve = sr;
        if (g == gens - 1u) final_gen_solve = sr;
        if ((g & 31u) == 31u || g == gens - 1u) {
            uint64_t d = S.check_energy_drift();
            if (d > max_drift) max_drift = d;
        }
    }
    auto t1 = std::chrono::steady_clock::now();
    double evolve_secs = std::chrono::duration<double>(t1 - t0).count();
    uint64_t state_digest = S.compute_digest();

    // Optional binary dump of final genomes for Rung 2 C2->3090 crisis-fork seeding
    if (!dump_genomes_path.empty()) {
        std::ofstream bf(dump_genomes_path, std::ios::binary);
        bf.write(reinterpret_cast<const char *>(S.genomes.data()), S.genomes.size() * sizeof(uint32_t));
    }

    // 2. Five Causal Evaluation Gates
    EvalResult ev_live   = evaluate_mode(S, seed, gens + 1u, MODE_LIVE);
    EvalResult ev_zero   = evaluate_mode(S, seed, gens + 1u, MODE_ZERO_MUTE);
    EvalResult ev_perm   = evaluate_mode(S, seed, gens + 1u, MODE_PERM_MUTE);
    EvalResult ev_swap   = evaluate_mode(S, seed, gens + 1u, MODE_PARTNER_SWAP);

    // Unmute recovery: run 2 generations muted, then 2 generations live!
    SimState S_rec = S;
    uint64_t tmp_s = 0ULL, tmp_t = 0ULL;
    step_generation(S_rec, seed, gens + 2u, true,  false, pivot_mode, tmp_s, tmp_t);
    step_generation(S_rec, seed, gens + 3u, true,  false, pivot_mode, tmp_s, tmp_t);
    step_generation(S_rec, seed, gens + 4u, false, false, pivot_mode, tmp_s, tmp_t);
    step_generation(S_rec, seed, gens + 5u, false, false, pivot_mode, tmp_s, tmp_t);
    EvalResult ev_unmute = evaluate_mode(S_rec, seed, gens + 6u, MODE_UNMUTE);
    max_drift = std::max({max_drift, ev_live.max_drift, ev_zero.max_drift, ev_perm.max_drift, ev_swap.max_drift, ev_unmute.max_drift, S_rec.check_energy_drift()});

    double mean_leff = measure_mean_leff(S, seed);
    uint32_t unique_dialects = 0u;
    double dialect_H = measure_dialect_entropy(S, unique_dialects);

    // 3. Fair Control A: Permanent No-Chirp Control (from Gen 0)
    SimState S_nochirp;
    S_nochirp.init(seed);
    for (uint32_t g = 0u; g < gens; ++g) {
        step_generation(S_nochirp, seed, g, true, false, pivot_mode, tmp_s, tmp_t);
    }
    EvalResult ev_nochirp = evaluate_mode(S_nochirp, seed, gens + 1u, MODE_ZERO_MUTE);
    max_drift = std::max(max_drift, S_nochirp.check_energy_drift());

    // 4. Fair Control B: Compute-Matched Random Search Control (no selection)
    SimState S_rand;
    S_rand.init(seed);
    for (uint32_t g = 0u; g < gens; ++g) {
        step_generation(S_rand, seed, g, false, true, pivot_mode, tmp_s, tmp_t);
    }
    EvalResult ev_rand = evaluate_mode(S_rand, seed, gens + 1u, MODE_LIVE);
    max_drift = std::max(max_drift, S_rand.check_energy_drift());

    double zero_drop_pp = (ev_live.solve_rate - ev_zero.solve_rate) * 100.0;
    double perm_drop_pp = (ev_live.solve_rate - ev_perm.solve_rate) * 100.0;
    double recovery_ratio = (ev_live.solve_rate > 1e-9) ? (ev_unmute.solve_rate / ev_live.solve_rate) : 0.0;
    double org_ticks_per_sec = ((double)gens * (double)TRIALS_PER_GEN * (double)N_ORG) / std::max(1e-6, evolve_secs);

    bool pass = (max_drift == 0ULL)
             && (ev_live.solve_rate >= 0.80)
             && (ev_live.mi_cond_tile_bits >= 1.50)
             && (ev_live.mi_p_value < 0.01)
             && (zero_drop_pp >= 50.0)
             && (perm_drop_pp >= 50.0)
             && (std::fabs(ev_zero.solve_rate - 0.25) <= 0.04)
             && (std::fabs(ev_perm.solve_rate - 0.25) <= 0.04)
             && (recovery_ratio >= 0.90)
             && (ev_nochirp.solve_rate <= 0.29)
             && (ev_rand.solve_rate <= 0.30);

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(6);
    oss << "{\n"
        << "  \"track\": \"thronglet_crucible_rung1_cpu\",\n"
        << "  \"seed\": " << seed << ",\n"
        << "  \"gens\": " << gens << ",\n"
        << "  \"pivot_mode\": " << pivot_mode << ",\n"
        << "  \"n_tiles\": " << N_TILES << ",\n"
        << "  \"n_organisms\": " << N_ORG << ",\n"
        << "  \"trials_per_gen\": " << TRIALS_PER_GEN << ",\n"
        << "  \"evolve_secs\": " << evolve_secs << ",\n"
        << "  \"org_ticks_per_sec\": " << org_ticks_per_sec << ",\n"
        << "  \"state_digest_hex\": \"0x" << std::hex << std::setw(16) << std::setfill('0') << state_digest << std::dec << "\",\n"
        << "  \"max_energy_drift\": " << max_drift << ",\n"
        << "  \"gen0_solve_rate\": " << gen0_solve << ",\n"
        << "  \"mid_solve_rate\": " << mid_solve << ",\n"
        << "  \"final_gen_solve_rate\": " << final_gen_solve << ",\n"
        << "  \"live_solve_rate\": " << ev_live.solve_rate << ",\n"
        << "  \"live_solves\": " << ev_live.total_solves << ",\n"
        << "  \"live_trials\": " << ev_live.total_trials << ",\n"
        << "  \"mi_raw_bits\": " << ev_live.mi_raw_bits << ",\n"
        << "  \"mi_mm_bits\": " << ev_live.mi_mm_bits << ",\n"
        << "  \"mi_cond_tile_bits\": " << ev_live.mi_cond_tile_bits << ",\n"
        << "  \"mi_null_max_bits\": " << ev_live.mi_null_max_bits << ",\n"
        << "  \"mi_p_value\": " << ev_live.mi_p_value << ",\n"
        << "  \"chirp_entropy_bits\": " << ev_live.chirp_entropy_bits << ",\n"
        << "  \"mean_chirp_popc\": " << ev_live.mean_chirp_popc << ",\n"
        << "  \"zero_mute_solve_rate\": " << ev_zero.solve_rate << ",\n"
        << "  \"zero_mute_drop_pp\": " << zero_drop_pp << ",\n"
        << "  \"perm_mute_solve_rate\": " << ev_perm.solve_rate << ",\n"
        << "  \"perm_mute_drop_pp\": " << perm_drop_pp << ",\n"
        << "  \"partner_swap_solve_rate\": " << ev_swap.solve_rate << ",\n"
        << "  \"unmute_recovery_solve_rate\": " << ev_unmute.solve_rate << ",\n"
        << "  \"unmute_recovery_ratio\": " << recovery_ratio << ",\n"
        << "  \"mean_functional_leff\": " << mean_leff << ",\n"
        << "  \"dialect_entropy_bits\": " << dialect_H << ",\n"
        << "  \"unique_dialects\": " << unique_dialects << ",\n"
        << "  \"control_no_chirp_solve_rate\": " << ev_nochirp.solve_rate << ",\n"
        << "  \"control_random_search_solve_rate\": " << ev_rand.solve_rate << ",\n"
        << "  \"pass\": " << (pass ? "true" : "false") << "\n"
        << "}\n";

    std::ofstream out(out_path);
    out << oss.str();
    out.close();
    std::cout << oss.str();
    return pass ? 0 : 1;
}
