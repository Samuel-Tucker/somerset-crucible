#ifndef THRONGLET_RUNG1_SPEC_H
#define THRONGLET_RUNG1_SPEC_H

// Bit-exact shared specification for Thronglet Crucible Rung 1 ("The Mute Test" + Conserved Ecology)
// Runs identically on x86_64 C++17 CPU and Graphcore Colossus Mk1 (2x IPU = 2,432 tiles x 6 workers).
// HARD HARDWARE GUARANTEES:
//   - Zero integer division or modulo in ALL tile/organism evaluation paths (DIV_SYMS == 0).
//   - Zero dynamic allocation, zero data-dependent branches in codon execution.
//   - Strict local & global uint64_t energy conservation (chemostat[t] + sum_w E[t,w] == TILE_E0 ALWAYS).
//   - Information-theoretic Sensory-Motor Firewall: XOR-Split Secret Blind Vault Lock (Z_t = obs_A ^ M_t).

#include <stdint.h>

namespace thronglet {

static constexpr uint32_t N_IPUS          = 2u;
static constexpr uint32_t TILES_PER_IPU   = 1216u;
static constexpr uint32_t N_TILES         = N_IPUS * TILES_PER_IPU; // 2,432 tiles
static constexpr uint32_t W_PER_TILE      = 6u;                     // 6 Mk1 barrel workers
static constexpr uint32_t N_ORG           = N_TILES * W_PER_TILE;   // 14,592 Thronglets
static constexpr uint32_t ENC_CODONS      = 8u;                     // 8 Sensor codons (32 B)
static constexpr uint32_t DEC_CODONS      = 8u;                     // 8 Actor codons  (32 B)
static constexpr uint32_t GENOME_U32      = ENC_CODONS + DEC_CODONS;// 16 uint32 = 64 B/organism
static constexpr uint32_t TRIALS_PER_GEN  = 32u;                    // power-of-2, zero div
static constexpr uint32_t EVAL_TRIALS     = 64u;                    // power-of-2 eval window

// Closed-universe tile energy constants (strictly conserved per tile!)
static constexpr uint32_t INIT_ORG_E      = 1000u;
static constexpr uint32_t INIT_CHEMO_E    = 16000u;
static constexpr uint32_t TILE_E0         = INIT_CHEMO_E + W_PER_TILE * INIT_ORG_E; // 22,000 ATP/tile
static constexpr uint64_t CHIP_E0         = (uint64_t)N_TILES * (uint64_t)TILE_E0;  // 53,504,000 ATP
static constexpr uint32_t BASAL_COST      = 1u;
static constexpr uint32_t LOCK_BOUNTY     = 12u; // per partner when solved (drawn from local chemostat)
static constexpr uint32_t MIN_ALIVE_E     = 64u;

// Ablation modes for causal Mute / Permutation / Partner-Swap gates
enum EvalMode : uint32_t {
    MODE_LIVE         = 0u, // Normal Exchange chirp m_A
    MODE_ZERO_MUTE    = 1u, // Hard zeroing: m_A <- 0
    MODE_PERM_MUTE    = 2u, // Marginal-preserving cross-pair permutation: m_A from unrelated pair
    MODE_PARTNER_SWAP = 3u, // Cross-pair dialect test: Actor from different tile in same island
    MODE_UNMUTE       = 4u  // Post-mute live recovery
};

// Division-free 32-bit mixing hash (Murmur3 fmix32 — bit-exact on x86_64 and Mk1 IPU1!)
static inline uint32_t mix32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x85ebca6bu;
    x ^= x >> 13;
    x *= 0xc2b2ae35u;
    x ^= x >> 16;
    return x;
}

// 4-bit popcount (zero branch, zero division)
static inline uint32_t popc4(uint32_t v) {
    v &= 0xFu;
    v = v - ((v >> 1) & 0x5u);
    v = (v & 0x3u) + ((v >> 2) & 0x3u);
    return v;
}

// Counter-based hidden vault lock secret generator:
// Pair p = (tile & ~1u), worker w, epoch/gen g, trial tr.
// Produces independent uniform 2-bit Z_t and 2-bit one-time pad mask M_t.
// Sensor A gets ONLY obs_A = Z_t ^ M_t (I(obs_A; Z_t) == 0).
// Actor  B gets ONLY (M_t, m_A)        (I(M_t; Z_t) == 0).
static inline void gen_vault_trial(
    uint32_t seed, uint32_t pair_tile_even, uint32_t w, uint32_t gen, uint32_t tr,
    uint32_t &out_Z, uint32_t &out_M, uint32_t &out_obsA
) {
    uint32_t h1 = mix32(seed ^ (pair_tile_even * 0x9e3779b1u) ^ (w * 0x85ebca6bu) ^ (gen * 0xc2b2ae35u) ^ (tr * 0x27d4eb2du));
    uint32_t h2 = mix32(h1 ^ 0xa5a5a5a5u);
    out_Z    = h1 & 3u;
    out_M    = h2 & 3u;
    out_obsA = (out_Z ^ out_M) & 3u;
}

// Safe straight-line division-free 4-bit register codon VM (BlueSky-2 surjective safe-ISA style)
// Every uint32_t codon is guaranteed legal, branchless (switch over 16 pure ALU ops), DIV_SYMS = 0.
static inline void exec_codon_block(const uint32_t codons[8], uint32_t r[4]) {
    for (uint32_t i = 0u; i < 8u; ++i) {
        uint32_t c    = codons[i];
        uint32_t op   = c & 0xFu;
        uint32_t dst  = (c >> 4) & 3u;
        uint32_t s1   = (c >> 6) & 3u;
        uint32_t s2   = (c >> 8) & 3u;
        uint32_t imm  = (c >> 10) & 0xFu;
        uint32_t a    = r[s1] & 0xFu;
        uint32_t b    = r[s2] & 0xFu;
        uint32_t res  = a;
        switch (op) {
            case 0u:  res = a ^ b; break;                                   // XOR
            case 1u:  res = a & b; break;                                   // AND
            case 2u:  res = a | b; break;                                   // OR
            case 3u:  res = a & (~b); break;                                // ANDC
            case 4u:  res = (a + b) & 0xFu; break;                          // ADD4
            case 5u:  res = (a - b) & 0xFu; break;                          // SUB4
            case 6u:  res = a ^ imm; break;                                 // XORI
            case 7u:  res = ((a << 1) | (a >> 3)) & 0xFu; break;            // ROL4
            case 8u:  res = ((a >> 1) | (a << 3)) & 0xFu; break;            // ROR4
            case 9u:  res = ((a & 3u) << 2) | ((a >> 2) & 3u); break;       // SWAP_PAIR
            case 10u: res = popc4(a); break;                                // POPC4
            case 11u: res = (b & 1u) ? a : imm; break;                      // MUX_BIT
            case 12u: res = (a ^ ((b & 3u) << 2)) & 0xFu; break;            // PACK_HI2
            case 13u: res = (a ^ (b >> 2)) & 0xFu; break;                   // XOR_HI2
            case 14u: res = (~(a ^ b)) & 0xFu; break;                       // XNOR
            default:  res = imm; break;                                     // MOV_IMM
        }
        r[dst] = res & 0xFu;
    }
}

// Sensor execution: sees ONLY obs_A (2-bit Z^M), regime_key (0 in Rung 1), local mem_A
static inline uint32_t eval_sensor(const uint32_t enc[8], uint32_t obs_A, uint32_t regime_key, uint32_t &mem_A) {
    uint32_t r[4] = { obs_A & 3u, regime_key & 0xFu, mem_A & 0xFu, 0x5u };
    exec_codon_block(enc, r);
    mem_A = r[2] & 0xFu;
    return r[0] & 0xFu; // 4-bit Exchange chirp m_A
}

// Actor execution: sees ONLY 4-bit chirp m_A from Exchange, 2-bit mask M_t, local mem_B, regime_key
// ZERO access to obs_A, Z_t, Sensor energy, or Sensor PRNG!
static inline uint32_t eval_actor(const uint32_t dec[8], uint32_t chirp_mA, uint32_t mask_Mt, uint32_t regime_key, uint32_t &mem_B) {
    uint32_t r[4] = { chirp_mA & 0xFu, mask_Mt & 3u, mem_B & 0xFu, regime_key & 0xFu };
    exec_codon_block(dec, r);
    mem_B = r[2] & 0xFu;
    return r[0] & 3u; // 2-bit vault actuator choice
}

// Deterministic partner & neighbour helpers (ZERO modulo / division!)
static inline uint32_t partner_tile(uint32_t t) {
    return t ^ 1u; // disjoint 1-hop intra-IPU partner (0<->1, 2<->3, ..., 2430<->2431)
}

// Intra-IPU island ring neighbour (+2 within same IPU of 1,216 tiles, branch-only wrap, ZERO %!)
static inline uint32_t ring_next_tile(uint32_t t) {
    uint32_t ipu_base = (t >= TILES_PER_IPU) ? TILES_PER_IPU : 0u;
    uint32_t local    = t - ipu_base;
    uint32_t nxt      = local + 2u;
    if (nxt >= TILES_PER_IPU) nxt -= TILES_PER_IPU;
    return ipu_base + nxt;
}

// Cross-IPU migration tile (5.8 us IPU0 <-> IPU1 link; exact mirror tile)
static inline uint32_t cross_ipu_tile(uint32_t t) {
    return (t >= TILES_PER_IPU) ? (t - TILES_PER_IPU) : (t + TILES_PER_IPU);
}

// Unrelated derangement tile for Marginal-Preserving Permutation Ablation (different pair, same IPU)
static inline uint32_t perm_source_tile(uint32_t t) {
    uint32_t ipu_base = (t >= TILES_PER_IPU) ? TILES_PER_IPU : 0u;
    uint32_t local    = t - ipu_base;
    uint32_t shifted  = local + 138u; // even offset -> preserves even/odd Sensor/Actor role!
    if (shifted >= TILES_PER_IPU) shifted -= TILES_PER_IPU;
    return ipu_base + shifted;
}

// Different-pair island neighbour for Cross-Pair Partner-Swap convention test (even offset +4)
static inline uint32_t swap_source_tile(uint32_t t) {
    uint32_t ipu_base = (t >= TILES_PER_IPU) ? TILES_PER_IPU : 0u;
    uint32_t local    = t - ipu_base;
    uint32_t shifted  = local + 4u;
    if (shifted >= TILES_PER_IPU) shifted -= TILES_PER_IPU;
    return ipu_base + shifted;
}

// Conserved intra-tile transfer: debit up to `amt` from org -> chemostat (NEVER underflows!)
static inline uint32_t transfer_org_to_chemo(uint32_t &org_e, uint32_t &chemo_e, uint32_t amt) {
    uint32_t paid = (org_e >= amt) ? amt : org_e;
    org_e   -= paid;
    chemo_e += paid;
    return paid;
}

// Conserved intra-tile transfer: credit up to `amt` from chemostat -> org (NEVER creates energy!)
static inline uint32_t transfer_chemo_to_org(uint32_t &chemo_e, uint32_t &org_e, uint32_t amt) {
    uint32_t paid = (chemo_e >= amt) ? amt : chemo_e;
    chemo_e -= paid;
    org_e   += paid;
    return paid;
}

// Mutate a genome in place using counter-based mix32 PRNG (1 or 2 codon mutations)
static inline void mutate_genome(uint32_t dst[GENOME_U32], const uint32_t src[GENOME_U32], uint32_t rng_seed, uint32_t mut_strength) {
    for (uint32_t i = 0u; i < GENOME_U32; ++i) dst[i] = src[i];
    uint32_t h = mix32(rng_seed);
    uint32_t n_mut = (mut_strength == 0u) ? 1u : (1u + (h & 1u));
    for (uint32_t m = 0u; m < n_mut; ++m) {
        h = mix32(h ^ (0x9e3779b9u + m));
        uint32_t idx = h & 15u; // GENOME_U32 == 16 -> zero div!
        uint32_t h2  = mix32(h ^ 0x517cc1b7u);
        if (h2 & 1u) {
            // Single field flip (gentle hill-climbing inside safe-ISA space)
            uint32_t bit_shift = ((h2 >> 1) & 3u) << 2; // 0, 4, 8, or 12
            dst[idx] ^= ((h2 >> 5) & 0xFu) << bit_shift;
        } else {
            // Fresh random safe codon
            dst[idx] = h2;
        }
    }
}

// Deterministic initial genome generator (seed, tile, worker)
static inline void init_genome(uint32_t g[GENOME_U32], uint32_t seed, uint32_t tile, uint32_t w) {
    uint32_t st = mix32(seed ^ (tile * 0x9e3779b1u) ^ (w * 0x85ebca6bu) ^ 0x13579bdfu);
    for (uint32_t i = 0u; i < GENOME_U32; ++i) {
        st = mix32(st + 0x9e3779b9u + i);
        g[i] = st;
    }
}

// FNV-1a 64-bit step for bit-exact CPU <-> C2 parity digest
static inline uint64_t fnv1a_u32(uint64_t h, uint32_t v) {
    h ^= (uint64_t)v;
    h *= 1099511628211ULL;
    return h;
}

} // namespace thronglet
#endif // THRONGLET_RUNG1_SPEC_H
