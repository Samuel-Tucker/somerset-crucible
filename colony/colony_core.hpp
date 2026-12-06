/*
 * colony_core.hpp — Portable Integer Island Colony Engine
 *
 * Implements:
 *   1. Counter-based stateless PRNG (CPU <-> tile bit-exact determinism)
 *   2. Non-affine carry-propagating Arena A target:
 *        T_v2F(a, b) = ((a & b) + rotl4(a, 1)) & 0xF
 *      with Latin 192 train / 64 held-out split
 *   3. Exact conserved-ATP closed ledger (0 drift checked every generation)
 *   4. Surprise-gated Meme64 horizontal transfer with automatic shadow rollback
 *   5. Strictly isolated island-ring migration with escrow conservation
 */
#pragma once

#include "gc_c2_tile_layout.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace somerset {

using namespace c2_layout;

// Portable integer bit helpers (zero compiler extensions required)
inline uint32_t pop4(uint32_t x) {
    x &= 15u;
    return (x & 1u) + ((x >> 1u) & 1u) + ((x >> 2u) & 1u) + ((x >> 3u) & 1u);
}

inline uint32_t popcount32(uint32_t x) {
    x = x - ((x >> 1u) & 0x55555555u);
    x = (x & 0x33333333u) + ((x >> 2u) & 0x33333333u);
    return (((x + (x >> 4u)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24u;
}

inline uint32_t popcount64(uint64_t x) {
    return popcount32(static_cast<uint32_t>(x & 0xFFFFFFFFull)) +
           popcount32(static_cast<uint32_t>(x >> 32u));
}

inline uint32_t rotl4(uint32_t x, uint32_t r) {
    r &= 3u;
    x &= 15u;
    return ((x << r) | (x >> (4u - r))) & 15u;
}

// Counter-based stateless RNG (Murmur3 finaliser)
enum RngPurpose : uint32_t {
    P_INIT = 1u, P_PLAY, P_HAZ, P_BIRTH, P_MUT, P_REC, P_MIG, P_MEME, P_WORLD, P_EVAL, P_SPLIT
};

inline uint32_t mix32(uint32_t x) {
    x ^= x >> 16u;
    x *= 0x7FEB352Du;
    x ^= x >> 15u;
    x *= 0x846CA68Bu;
    x ^= x >> 16u;
    return x;
}

inline uint32_t counter_rng(uint32_t seed, uint32_t gen, uint32_t tile,
                            uint32_t slot, uint32_t purpose, uint32_t ctr) {
    uint32_t h = mix32(seed ^ 0x9E3779B1u);
    h = mix32(h ^ (gen * 0xC2B2AE35u));
    h = mix32(h ^ (tile * 0x85EBCA6Bu) ^ (slot << 24u));
    h = mix32(h ^ (purpose * 0x27D4EB2Du) ^ (ctr * 0x165667B1u));
    return h;
}

// Default conserved-ATP configuration
inline ColonyConfig default_config(uint32_t seed, uint32_t n_tiles = N_TILES_FULL,
                                   uint32_t n_islands = N_ISLANDS) {
    ColonyConfig c{};
    c.seed            = seed;
    c.n_tiles         = n_tiles;
    c.n_islands       = n_islands;
    c.k_stages        = 4u;
    c.shock_log2      = 3u;   // 1/8 stages shocked
    c.mute            = 0u;
    c.frozen          = 0u;
    c.meme_mode       = 2u;   // surprise-gated + shadow revert
    c.E0              = 300u;
    c.R0              = 6000u;
    c.CAP             = 600u;
    c.THETA           = 250u;
    c.E_CHILD         = 150u;
    c.TAX             = 30u;
    c.THETA_MIG       = 250u;
    c.U_SOLO          = 96u;
    c.GSH             = 1u;
    c.M_BASE          = 60u;
    c.OPS_SH          = 8u;
    c.CHIRP_SH        = 4u;
    c.HAZ_LOG2        = 4u;   // 1/16 hazard death probability
    c.MIG_LOG2        = 1u;   // 1/2 migration offer rate
    c.REC_LOG2        = 2u;   // 1/4 recombination rate
    c.STAGE_EXACT     = 16u;
    c.STAGE_LURE      = 5u;
    c.VAULT_PER_STAGE = 2u;
    c.MEME_COST       = 8u;
    c.SHOCKFAIL_MIN   = 2u;
    c.PARTIAL_MUL     = 2u;
    return c;
}

// Non-affine carry-propagating Arena A target: T_v2F(a, b) = ((a & b) + rotl4(a, 1)) & 0xF
inline uint32_t target_v2f(uint32_t a, uint32_t b) {
    return (((a & b) + rotl4(a, 1u)) & 15u);
}

struct ArenaWorld {
    uint8_t T[REFERENTS_TOTAL];
    uint8_t heldout[REFERENTS_TOTAL];
    uint8_t train_list[REFERENTS_TRAIN];
    uint8_t heldout_list[REFERENTS_TOTAL - REFERENTS_TRAIN];
    uint8_t ka, kb, ky;
    uint8_t sigma[16];
};

inline void build_arena_world(ArenaWorld& w, uint32_t seed, uint32_t regime = 0u) {
    uint32_t r = counter_rng(seed, regime, 0u, 0u, P_WORLD, 0u);
    w.ka = static_cast<uint8_t>(r & 15u);
    w.kb = static_cast<uint8_t>((r >> 4u) & 15u);
    w.ky = static_cast<uint8_t>((r >> 8u) & 15u);

    for (uint32_t i = 0u; i < 16u; ++i) w.sigma[i] = static_cast<uint8_t>(i);
    for (uint32_t i = 15u; i > 0u; --i) {
        uint32_t q = counter_rng(seed, 0u, 0u, 0u, P_SPLIT, i) & 0xFFFFu;
        uint32_t j = (q * (i + 1u)) >> 16u;
        std::swap(w.sigma[i], w.sigma[j]);
    }

    uint32_t nt = 0u, nh = 0u;
    for (uint32_t idx = 0u; idx < REFERENTS_TOTAL; ++idx) {
        uint32_t a = idx & 15u;
        uint32_t b = idx >> 4u;
        w.T[idx] = static_cast<uint8_t>(target_v2f(a ^ w.ka, b ^ w.kb) ^ w.ky);
        bool ho = (((b ^ w.sigma[a]) & 12u) == 0u);
        w.heldout[idx] = ho ? 1u : 0u;
        if (ho) w.heldout_list[nh++] = static_cast<uint8_t>(idx);
        else    w.train_list[nt++]   = static_cast<uint8_t>(idx);
    }
}

// 4-bit nibble VM interpreter
inline uint32_t decode_imm4(uint32_t c) {
    return (((c >> 10u) & 1u) << 3u) | (c >> 13u);
}

inline uint32_t run_bank(const uint16_t* bank, uint8_t* reg) {
    uint32_t ops = 0u;
    for (uint32_t i = 0u; i < BANK_CODONS; ++i) {
        uint32_t c  = bank[i];
        uint32_t op = c & 15u;
        uint32_t d  = (c >> 4u) & 7u;
        uint32_t s1 = reg[(c >> 7u) & 7u];
        uint32_t s2 = reg[(c >> 10u) & 7u];
        uint32_t sh = (c >> 13u) & 3u;
        uint32_t v  = 0u;
        switch (op) {
            case OP_NOP:  continue;
            case OP_MOV:  v = s1; break;
            case OP_MOVI: v = decode_imm4(c); break;
            case OP_AND:  v = s1 & s2; break;
            case OP_OR:   v = s1 | s2; break;
            case OP_XOR:  v = s1 ^ s2; break;
            case OP_ADD:  v = (s1 + s2) & 15u; break;
            case OP_SUB:  v = (s1 - s2) & 15u; break;
            case OP_NOT:  v = (~s1) & 15u; break;
            case OP_ROTL: v = rotl4(s1, sh); break;
            case OP_SHR:  v = (s1 >> sh) & 15u; break;
            case OP_ANDI: v = s1 & decode_imm4(c); break;
            case OP_XORI: v = s1 ^ decode_imm4(c); break;
            case OP_SHL:  v = (s1 << sh) & 15u; break;
            case OP_EQ:   v = (s1 == s2) ? 15u : 0u; break;
            case OP_ANDX: v = (reg[d] ^ (s1 & s2)) & 15u; break;
        }
        reg[d] = static_cast<uint8_t>(v & 15u);
        ++ops;
    }
    return ops;
}

struct EpisodeResult {
    uint32_t credit;
    uint32_t sops;
    uint32_t rops;
    uint32_t chirp;
    uint32_t exact;
    uint32_t scored;
    uint32_t shockfail;
    uint32_t vault;
};

inline EpisodeResult run_episode(const ColonyConfig& cf, const ArenaWorld& w,
                                 const uint16_t* gs, const uint16_t* gr,
                                 uint32_t gen, uint32_t tile, uint32_t pairkey,
                                 uint32_t ctr0, uint32_t purpose) {
    EpisodeResult e{};
    uint8_t sreg[8]{}, rreg[8]{};
    uint32_t all_exact = 1u;
    uint32_t prev_mem  = 0u;

    for (uint32_t t = 0u; t < cf.k_stages; ++t) {
        uint32_t r0 = counter_rng(cf.seed, gen, tile, pairkey, purpose, ctr0 + t * 4u + 0u);
        uint32_t r1 = counter_rng(cf.seed, gen, tile, pairkey, purpose, ctr0 + t * 4u + 1u);
        uint32_t ref = w.train_list[((r0 & 0xFFFFu) * REFERENTS_TRAIN) >> 16u];
        uint32_t a = ref & 15u;
        uint32_t b = ref >> 4u;

        bool shocked = ((r1 & ((1u << cf.shock_log2) - 1u)) == 0u);
        uint32_t bel = shocked ? (((r1 >> 8u) & 1u) ? BEL_BOTH : BEL_NEITHER) : BEL_TRUE;
        uint32_t gate = shocked ? 0u : 15u;
        uint32_t a_seen = (bel == BEL_TRUE) ? a : ((bel == BEL_BOTH) ? ((r1 >> 12u) & 15u) : 0u);

        sreg[0] = static_cast<uint8_t>((r1 >> 16u) & 15u); // nuisance init: silence != 0
        sreg[1] = static_cast<uint8_t>(a_seen);
        sreg[2] = static_cast<uint8_t>(bel);
        sreg[3] = static_cast<uint8_t>(gate);
        e.sops += run_bank(gs, sreg);
        uint32_t m = cf.mute ? 0u : (sreg[0] & 15u);
        e.chirp += pop4(m);

        rreg[0] = static_cast<uint8_t>((r1 >> 20u) & 15u);
        rreg[1] = static_cast<uint8_t>(m);
        rreg[2] = static_cast<uint8_t>(b);
        rreg[3] = static_cast<uint8_t>(gate);
        e.rops += run_bank(gr, rreg);
        uint32_t y = rreg[0] & 15u;

        uint32_t target = shocked ? 0u : ((w.T[ref] ^ prev_mem) & 15u);
        prev_mem = shocked ? 0u : ((a ^ w.ka) & 1u);

        if (y == target) {
            e.credit += cf.STAGE_EXACT;
            if (!shocked) ++e.exact;
        } else {
            all_exact = 0u;
            if (shocked) ++e.shockfail;
            if (y == b) e.credit += cf.STAGE_LURE;
            else        e.credit += cf.PARTIAL_MUL * pop4(~(y ^ target));
        }
        if (!shocked) ++e.scored;
    }
    if (all_exact) {
        e.credit += cf.VAULT_PER_STAGE * cf.k_stages;
        e.vault = 1u;
    }
    return e;
}

inline void mutate_genome(uint16_t* g, uint32_t seed, uint32_t gen,
                          uint32_t tile, uint32_t slot, uint32_t salt) {
    uint32_t r  = counter_rng(seed, gen, tile, slot, P_MUT, salt);
    uint32_t nm = ((r & 7u) < 4u) ? 0u : (((r & 7u) == 7u) ? 2u : 1u);
    for (uint32_t i = 0u; i < nm; ++i) {
        uint32_t q    = counter_rng(seed, gen, tile, slot, P_MUT, salt + 1u + i);
        uint32_t idx  = q & 31u;
        uint32_t kind = (q >> 5u) & 7u;
        uint32_t v    = q >> 16u;
        uint32_t c    = g[idx];
        switch (kind) {
            case 0u: c = (c & ~0x000Fu) | (v & 0x000Fu); break;
            case 1u: c = (c & ~0x0070u) | ((v << 4u) & 0x0070u); break;
            case 2u: c = (c & ~0x0380u) | ((v << 7u) & 0x0380u); break;
            case 3u: c = (c & ~0x1C00u) | ((v << 10u) & 0x1C00u); break;
            case 4u: c = (c & ~0xE000u) | ((v << 13u) & 0xE000u); break;
            default: c = v & 0xFFFFu; break;
        }
        g[idx] = static_cast<uint16_t>(c);
    }
}

inline uint32_t lowest_free_slot(uint32_t alive) {
    for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
        if (!((alive >> i) & 1u)) return i;
    }
    return SLOTS_PER_TILE;
}

// Multiply-high reciprocals for n in 1..6 (division-free)
inline uint32_t div_small(uint32_t x, uint32_t n) {
    static constexpr uint32_t RECIP[7] = {0u, 65536u, 32768u, 21846u, 16384u, 13108u, 10923u};
    return (n >= 1u && n <= 6u) ? ((x * RECIP[n]) >> 16u) : 0u;
}

inline void init_tile(const ColonyConfig& cf, TileState& T, uint32_t tile) {
    T = TileState{};
    for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
        for (uint32_t c = 0u; c < CODONS_PER_GENOME; ++c) {
            T.genome[i][c] = static_cast<uint16_t>(
                counter_rng(cf.seed, 0xFFFFFFFFu, tile, i, P_INIT, c) & 0xFFFFu);
        }
        T.energy[i] = cf.E0;
    }
    T.alive     = (1u << SLOTS_PER_TILE) - 1u;
    T.reservoir = cf.R0;
}

inline uint32_t donor_tile_for(uint32_t tile, uint32_t gen,
                               uint32_t n_tiles, uint32_t n_islands) {
    uint32_t per_isl = n_tiles / n_islands;
    uint32_t isl     = tile / per_isl;
    uint32_t local   = tile - isl * per_isl;
    uint32_t off     = 1u << ((gen >> 1u) & 3u);
    if (off >= per_isl) off = 1u;
    uint32_t d;
    if (gen & 1u) d = (local + off >= per_isl) ? (local + off - per_isl) : (local + off);
    else          d = (local >= off) ? (local - off) : (local + per_isl - off);
    return isl * per_isl + d;
}

struct TileStepStats {
    uint32_t stages_exact;
    uint32_t stages_scored;
};

inline TileStepStats step_tile_phaseA(const ColonyConfig& cf, const ArenaWorld& w,
                                      TileState& T, uint32_t gen, uint32_t tile,
                                      MigrationOffer& offer_out) {
    TileStepStats st{};
    uint32_t credit[SLOTS_PER_TILE]{};
    uint32_t ops[SLOTS_PER_TILE]{};
    uint32_t chirp[SLOTS_PER_TILE]{};
    uint32_t shockfail[SLOTS_PER_TILE]{};
    uint32_t partners[SLOTS_PER_TILE]{};

    uint32_t n = popcount32(T.alive);
    for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
        for (uint32_t j = 0u; j < SLOTS_PER_TILE; ++j) {
            if (i == j || !((T.alive >> i) & 1u) || !((T.alive >> j) & 1u)) continue;
            EpisodeResult e = run_episode(cf, w, &T.genome[i][0], &T.genome[j][BANK_CODONS],
                                          gen, tile, i * 8u + j, 0u, P_PLAY);
            credit[i]    += e.credit;
            credit[j]    += e.credit;
            ops[i]       += e.sops;
            ops[j]       += e.rops;
            chirp[i]     += e.chirp;
            shockfail[i] += e.shockfail;
            shockfail[j] += e.shockfail;
            partners[i]  += 1u;
            partners[j]  += 1u;
            st.stages_exact  += e.exact;
            st.stages_scored += e.scored;
        }
    }

    // 1. Conserved ATP payouts from reservoir
    uint32_t claim[SLOTS_PER_TILE]{};
    uint32_t sum_claim = 0u;
    for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
        if (!((T.alive >> i) & 1u)) continue;
        uint32_t c_avg = (partners[i] > 0u) ? div_small(credit[i], partners[i]) : 0u;
        uint32_t solo  = (n > 0u) ? div_small(cf.U_SOLO, n) : 0u;
        claim[i] = solo + (c_avg >> cf.GSH);
        sum_claim += claim[i];
    }

    uint32_t scale_sh = 0u;
    while (sum_claim > 0u && (sum_claim >> scale_sh) > T.reservoir) ++scale_sh;

    for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
        if (!((T.alive >> i) & 1u)) continue;
        uint32_t pay = claim[i] >> scale_sh;
        if (pay > T.reservoir) pay = T.reservoir;
        T.reservoir -= pay;
        T.energy[i] += pay;
        if (T.energy[i] > cf.CAP) {
            uint32_t excess = T.energy[i] - cf.CAP;
            T.energy[i] = cf.CAP;
            T.reservoir += excess;
        }
        T.income[i]   = pay;
        T.ema_fast[i] = (T.age[i] == 0u) ? pay : ((T.ema_fast[i] + pay) >> 1u);
        T.ema_slow[i] = (T.age[i] == 0u) ? pay : (((T.ema_slow[i] * 3u) + pay) >> 2u);
        T.age[i]     += 1u;
    }

    // 2. Metabolism (returned to reservoir) & starvation
    for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
        if (!((T.alive >> i) & 1u)) continue;
        uint32_t met = cf.M_BASE + (ops[i] >> cf.OPS_SH) + (chirp[i] >> cf.CHIRP_SH);
        if (met >= T.energy[i]) {
            T.reservoir += T.energy[i];
            T.energy[i] = 0u;
            T.alive &= ~(1u << i);
            T.shadow_valid[i] = 0u;
            ++T.starved;
        } else {
            T.energy[i] -= met;
            T.reservoir += met;
        }
    }

    // 3. Stochastic hazard deaths (energy returned to reservoir)
    if (!cf.frozen) {
        for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
            if (!((T.alive >> i) & 1u)) continue;
            uint32_t r = counter_rng(cf.seed, gen, tile, i, P_HAZ, 0u);
            if ((r & ((1u << cf.HAZ_LOG2) - 1u)) == 0u) {
                T.reservoir += T.energy[i];
                T.energy[i] = 0u;
                T.alive &= ~(1u << i);
                T.shadow_valid[i] = 0u;
                ++T.hazard_deaths;
            }
        }
    }

    // 4. Surprise-gated Meme64 horizontal transfer + automatic shadow rollback
    if (!cf.frozen && cf.meme_mode > 0u) {
        uint32_t donor = SLOTS_PER_TILE, best_e = 0u;
        for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
            if (((T.alive >> i) & 1u) && T.age[i] >= 1u && T.energy[i] > best_e) {
                best_e = T.energy[i];
                donor = i;
            }
        }
        for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
            if (!((T.alive >> i) & 1u) || T.age[i] < 1u) continue;
            if (cf.meme_mode == 2u && T.shadow_valid[i]) {
                if (T.income[i] < T.shadow_inc[i]) {
                    for (uint32_t q = 0u; q < MEME64_CODONS; ++q) {
                        T.genome[i][BANK_CODONS + T.shadow_off[i] * 4u + q] = T.shadow[i][q];
                    }
                    ++T.meme_revert;
                }
                T.shadow_valid[i] = 0u;
                continue;
            }
            uint32_t r = counter_rng(cf.seed, gen, tile, i, P_MEME, 0u);
            bool trig = (cf.meme_mode == 1u)
                ? ((r & 7u) == 0u)
                : (((T.ema_fast[i] << 3u) < (T.ema_slow[i] * 7u)) ||
                   (shockfail[i] >= cf.SHOCKFAIL_MIN));
            if (!trig || donor == SLOTS_PER_TILE || donor == i || T.energy[i] <= cf.MEME_COST) {
                continue;
            }
            uint32_t off = (r >> 8u) & 3u;
            for (uint32_t q = 0u; q < MEME64_CODONS; ++q) {
                T.shadow[i][q] = T.genome[i][BANK_CODONS + off * 4u + q];
                T.genome[i][BANK_CODONS + off * 4u + q] =
                    T.genome[donor][BANK_CODONS + off * 4u + q];
            }
            T.energy[i] -= cf.MEME_COST;
            T.reservoir += cf.MEME_COST;
            ++T.meme_up;
            if (cf.meme_mode == 2u) {
                T.shadow_valid[i] = 1u;
                T.shadow_off[i]   = off;
                T.shadow_inc[i]   = T.income[i];
            }
        }
    }

    // 5. Post island-ring migration offer (escrow deducted cleanly here)
    offer_out = MigrationOffer{};
    if (!cf.frozen) {
        uint32_t r = counter_rng(cf.seed, gen, tile, 0u, P_MIG, 0u);
        if ((r & ((1u << cf.MIG_LOG2) - 1u)) == 0u) {
            uint32_t p = SLOTS_PER_TILE, best = 0u;
            for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
                if (((T.alive >> i) & 1u) && T.age[i] >= 1u &&
                    T.energy[i] >= cf.THETA_MIG && T.ema_slow[i] + 1u > best) {
                    best = T.ema_slow[i] + 1u;
                    p = i;
                }
            }
            if (p != SLOTS_PER_TILE) {
                T.energy[p] -= cf.E_CHILD;
                offer_out.valid  = 1u;
                offer_out.energy = cf.E_CHILD;
                for (uint32_t c = 0u; c < CODONS_PER_GENOME; ++c) {
                    offer_out.genome[c] = T.genome[p][c];
                }
                mutate_genome(offer_out.genome, cf.seed, gen, tile, 7u, 0u);
            }
        }
    }
    return st;
}

inline void step_tile_phaseB(const ColonyConfig& cf, TileState& T,
                             const MigrationOffer& in, uint32_t gen, uint32_t tile) {
    if (cf.frozen) return;

    // 1. Local births from tested parents
    uint32_t child_ctr = 0u;
    while (true) {
        uint32_t f = lowest_free_slot(T.alive);
        if (f == SLOTS_PER_TILE) break;

        uint32_t p = SLOTS_PER_TILE, best = 0u;
        for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
            if (((T.alive >> i) & 1u) && T.age[i] >= 1u &&
                T.energy[i] >= cf.THETA && T.ema_slow[i] + 1u > best) {
                best = T.ema_slow[i] + 1u;
                p = i;
            }
        }
        if (p == SLOTS_PER_TILE) break;

        // Optional mate for crossover within same tile
        uint32_t mate = p;
        uint32_t rc = counter_rng(cf.seed, gen, tile, f, P_REC, child_ctr);
        if ((rc & ((1u << cf.REC_LOG2) - 1u)) == 0u) {
            uint32_t best2 = 0u;
            for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
                if (i != p && ((T.alive >> i) & 1u) && T.age[i] >= 1u &&
                    T.ema_slow[i] + 1u > best2) {
                    best2 = T.ema_slow[i] + 1u;
                    mate = i;
                }
            }
        }

        T.energy[p] -= (cf.E_CHILD + cf.TAX);
        T.reservoir += cf.TAX;

        for (uint32_t c = 0u; c < CODONS_PER_GENOME; ++c) {
            bool from_mate = (mate != p) && (c >= BANK_CODONS);
            T.genome[f][c] = from_mate ? T.genome[mate][c] : T.genome[p][c];
        }
        mutate_genome(T.genome[f], cf.seed, gen, tile, f, child_ctr * 8u);
        T.energy[f]       = cf.E_CHILD;
        T.age[f]          = 0u;
        T.ema_fast[f]     = 0u;
        T.ema_slow[f]     = 0u;
        T.income[f]       = 0u;
        T.shadow_valid[f] = 0u;
        T.alive |= (1u << f);
        ++T.births;
        ++child_ctr;
    }

    // 2. Receive island-ring migrant (or return escrow cleanly to reservoir)
    if (in.valid) {
        uint32_t f = lowest_free_slot(T.alive);
        if (f == SLOTS_PER_TILE) {
            T.reservoir += in.energy;
            ++T.escrow_returned;
        } else {
            for (uint32_t c = 0u; c < CODONS_PER_GENOME; ++c) {
                T.genome[f][c] = in.genome[c];
            }
            T.energy[f]       = in.energy;
            T.age[f]          = 0u;
            T.ema_fast[f]     = 0u;
            T.ema_slow[f]     = 0u;
            T.income[f]       = 0u;
            T.shadow_valid[f] = 0u;
            T.alive |= (1u << f);
            ++T.mig_in;
        }
    }
}

struct ColonyLedger {
    uint64_t total_energy;
    uint64_t organism_energy;
    uint64_t reservoir_energy;
    uint64_t escrow_energy;
    int64_t  drift;
};

inline ColonyLedger measure_ledger(const std::vector<TileState>& tiles,
                                   const std::vector<MigrationOffer>& offers,
                                   uint64_t expected_total) {
    ColonyLedger L{};
    for (const auto& T : tiles) {
        L.reservoir_energy += T.reservoir;
        for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
            if ((T.alive >> i) & 1u) L.organism_energy += T.energy[i];
        }
    }
    for (const auto& o : offers) {
        if (o.valid) L.escrow_energy += o.energy;
    }
    L.total_energy = L.organism_energy + L.reservoir_energy + L.escrow_energy;
    L.drift = static_cast<int64_t>(L.total_energy) - static_cast<int64_t>(expected_total);
    return L;
}

inline uint64_t digest_colony(const std::vector<TileState>& tiles) {
    uint64_t h = FNV1A64_OFFSET;
    for (const auto& T : tiles) h = digest_tile(h, T);
    return h;
}

} // namespace somerset
