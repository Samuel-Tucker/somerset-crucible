/*
 * gc_c2_tile_layout.hpp — Somerset Crucible Distributed-SRAM Tile Layout Spec
 *
 * Portable C++17 integer-only specification matching the verified dual-IPU
 * Graphcore GC-C2 physical silicon topology:
 *   - 2,432 independent tiles (2 x 1,216 tiles)
 *   - 8 strictly isolated islands x 304 tiles per island (zero cross-island leak)
 *   - 6 hardware worker slots per tile = 14,592 simultaneous organism slots
 *   - 32 codons per organism (bank A: 0..15 sender, bank B: 16..31 receiver)
 *   - Meme64 horizontal transfer unit: 4 x 16-bit codons = 64 bits
 *   - Exact conserved-ATP integer ledger: sum(energy) + sum(reservoir) + sum(escrow) == E_TOTAL
 *   - Division-free arithmetic on hot paths (multiply-high & bit shifts)
 *   - Per-tile SRAM footprint < 1.5 KiB (against ~160 KiB usable per-tile SRAM)
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace somerset {
namespace c2_layout {

inline constexpr uint32_t SPEC_VERSION      = 0x00020001u;
inline constexpr uint32_t N_TILES_FULL      = 2432u;   // Dual GC-C2 physical tiles
inline constexpr uint32_t SLOTS_PER_TILE    = 6u;      // 6 hardware worker threads/tile
inline constexpr uint32_t N_ORGANISMS_FULL  = N_TILES_FULL * SLOTS_PER_TILE; // 14,592
inline constexpr uint32_t N_ISLANDS         = 8u;
inline constexpr uint32_t TILES_PER_ISLAND  = N_TILES_FULL / N_ISLANDS;      // 304
inline constexpr uint32_t CODONS_PER_GENOME = 32u;     // 0..15 sender, 16..31 receiver
inline constexpr uint32_t BANK_CODONS       = 16u;
inline constexpr uint32_t MEME64_CODONS     = 4u;      // 4 x 16-bit = 64-bit motif slice
inline constexpr uint32_t K_MAX_STAGES      = 8u;
inline constexpr uint32_t REFERENTS_TOTAL   = 256u;
inline constexpr uint32_t REFERENTS_TRAIN   = 192u;    // 64 Latin held-out
inline constexpr uint32_t TILE_SRAM_BUDGET  = 163840u; // ~160 KiB usable tile SRAM

// 4-valued Belnap epistemic logic codes (told_true | (told_false << 1))
enum BelnapCode : uint32_t {
    BEL_NEITHER = 0u,
    BEL_TRUE    = 1u,
    BEL_FALSE   = 2u,
    BEL_BOTH    = 3u
};

// 16 integer opcodes for the 4-bit nibble VM
// Codon bit layout: op[3:0] | dst[6:4] | s1[9:7] | s2[12:10] | imm3[15:13]
enum Opcode : uint32_t {
    OP_NOP  = 0u,
    OP_MOV  = 1u,
    OP_MOVI = 2u,
    OP_AND  = 3u,
    OP_OR   = 4u,
    OP_XOR  = 5u,
    OP_ADD  = 6u,
    OP_SUB  = 7u,
    OP_NOT  = 8u,
    OP_ROTL = 9u,
    OP_SHR  = 10u,
    OP_ANDI = 11u,
    OP_XORI = 12u,
    OP_SHL  = 13u,
    OP_EQ   = 14u,
    OP_ANDX = 15u  // dst = dst XOR (s1 AND s2)
};

// Word-aligned per-tile state (exact 32-bit word ABI for host/IPU parity)
struct alignas(4) TileState {
    uint16_t genome[SLOTS_PER_TILE][CODONS_PER_GENOME];     // 384 B
    uint32_t energy[SLOTS_PER_TILE];                        // 24 B
    uint32_t age[SLOTS_PER_TILE];                           // 24 B
    uint32_t ema_fast[SLOTS_PER_TILE];                      // 24 B
    uint32_t ema_slow[SLOTS_PER_TILE];                      // 24 B
    uint32_t income[SLOTS_PER_TILE];                        // 24 B
    uint32_t shadow_valid[SLOTS_PER_TILE];                  // 24 B
    uint32_t shadow_off[SLOTS_PER_TILE];                    // 24 B
    uint32_t shadow_inc[SLOTS_PER_TILE];                    // 24 B
    uint16_t shadow[SLOTS_PER_TILE][MEME64_CODONS];         // 48 B
    uint32_t alive;                                         // bitmask [0..5]
    uint32_t reservoir;                                     // tile ATP bank
    uint32_t births;
    uint32_t starved;
    uint32_t hazard_deaths;
    uint32_t mig_in;
    uint32_t meme_up;
    uint32_t meme_revert;
    uint32_t escrow_returned;
};

struct alignas(4) MigrationOffer {
    uint32_t valid;
    uint32_t energy;
    uint16_t genome[CODONS_PER_GENOME];
};

struct alignas(4) ColonyConfig {
    uint32_t seed;
    uint32_t n_tiles;
    uint32_t n_islands;
    uint32_t k_stages;
    uint32_t shock_log2;
    uint32_t mute;          // 1 = force channel message to 0 (Mute Test)
    uint32_t frozen;        // 1 = freeze births/migration/memes
    uint32_t meme_mode;     // 0 = off, 1 = unconditional, 2 = surprise-gated + shadow revert
    // Conserved ATP economy parameters
    uint32_t E0;
    uint32_t R0;
    uint32_t CAP;
    uint32_t THETA;
    uint32_t E_CHILD;
    uint32_t TAX;
    uint32_t THETA_MIG;
    uint32_t U_SOLO;
    uint32_t GSH;
    uint32_t M_BASE;
    uint32_t OPS_SH;
    uint32_t CHIRP_SH;
    uint32_t HAZ_LOG2;
    uint32_t MIG_LOG2;
    uint32_t REC_LOG2;
    uint32_t STAGE_EXACT;
    uint32_t STAGE_LURE;
    uint32_t VAULT_PER_STAGE;
    uint32_t MEME_COST;
    uint32_t SHOCKFAIL_MIN;
    uint32_t PARTIAL_MUL;
};

// Static ABI invariants verified at compile time
static_assert(N_TILES_FULL % N_ISLANDS == 0u, "Tiles must partition evenly across islands");
static_assert(N_ORGANISMS_FULL == 14592u, "Dual-IPU GC-C2 canonical organism slot count");
static_assert(sizeof(TileState) % 4u == 0u, "TileState must be 32-bit word aligned");
static_assert(sizeof(MigrationOffer) % 4u == 0u, "MigrationOffer must be 32-bit word aligned");
static_assert(sizeof(ColonyConfig) % 4u == 0u, "ColonyConfig must be 32-bit word aligned");
static_assert(sizeof(TileState) + sizeof(MigrationOffer) < 1536u,
              "Per-tile state must stay strictly under 1.5 KiB SRAM budget");

inline constexpr uint32_t TILE_U32_WORDS  = static_cast<uint32_t>(sizeof(TileState) / 4u);
inline constexpr uint32_t OFFER_U32_WORDS = static_cast<uint32_t>(sizeof(MigrationOffer) / 4u);

// Canonical FNV-1a 64-bit state digest over 32-bit words
inline constexpr uint64_t FNV1A64_OFFSET = 0xCBF29CE484222325ull;
inline constexpr uint64_t FNV1A64_PRIME  = 0x100000001B3ull;

inline uint64_t fnv_u32(uint64_t h, uint32_t v) {
    for (uint32_t b = 0u; b < 4u; ++b) {
        h ^= (v >> (8u * b)) & 0xFFu;
        h *= FNV1A64_PRIME;
    }
    return h;
}

inline uint64_t digest_tile(uint64_t h, const TileState& T) {
    for (uint32_t i = 0u; i < SLOTS_PER_TILE; ++i) {
        for (uint32_t c = 0u; c < CODONS_PER_GENOME; ++c) {
            h = fnv_u32(h, T.genome[i][c]);
        }
        h = fnv_u32(h, T.energy[i]);
        h = fnv_u32(h, T.age[i]);
        h = fnv_u32(h, T.ema_fast[i]);
        h = fnv_u32(h, T.ema_slow[i]);
        h = fnv_u32(h, T.income[i]);
        h = fnv_u32(h, T.shadow_valid[i]);
        h = fnv_u32(h, T.shadow_off[i]);
        h = fnv_u32(h, T.shadow_inc[i]);
        for (uint32_t c = 0u; c < MEME64_CODONS; ++c) {
            h = fnv_u32(h, T.shadow[i][c]);
        }
    }
    h = fnv_u32(h, T.alive);
    h = fnv_u32(h, T.reservoir);
    h = fnv_u32(h, T.births);
    h = fnv_u32(h, T.starved);
    h = fnv_u32(h, T.hazard_deaths);
    h = fnv_u32(h, T.mig_in);
    h = fnv_u32(h, T.meme_up);
    h = fnv_u32(h, T.meme_revert);
    h = fnv_u32(h, T.escrow_returned);
    return h;
}

} // namespace c2_layout
} // namespace somerset
