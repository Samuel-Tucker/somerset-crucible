// W6-FIX Thronglet-Stitch. CPU simulation of a 14,592-organism colony.
// The locked protocol defines the experiment and the limits of its hardware claims.

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <stdexcept>
#include <CommonCrypto/CommonDigest.h>


namespace w4a1 {

// ============================================================================
// 1. Hardware & Colony Constants (Exact GC-C2 Colossus Mk1 Geometry)
// ============================================================================
static constexpr uint32_t N_IPUS          = 2u;
static constexpr uint32_t TILES_PER_IPU   = 1216u;
static constexpr uint32_t N_TILES         = N_IPUS * TILES_PER_IPU; // 2,432 tiles
static constexpr uint32_t W_PER_TILE      = 6u;                     // 6 barrel workers/tile
static constexpr uint32_t N_ORG           = N_TILES * W_PER_TILE;   // 14,592 Thronglets
static constexpr uint32_t N_ISLANDS       = 16u;
static constexpr uint32_t TILES_PER_ISL   = N_TILES / N_ISLANDS;    // 152 tiles/island
static constexpr uint32_t ORG_PER_ISL     = TILES_PER_ISL * W_PER_TILE; // 912 orgs/island

static constexpr uint32_t L_MAX           = 12u; // 12 germline codons (48 B/worker)
static constexpr uint32_t N_PRIM_OPS      = 16u; // op 0..15
static constexpr uint32_t LIB_MAX         = 16u; // op 16..31 (M = 16 abstractions)
static constexpr uint32_t LIB_BODY_MAX    = 4u;  // 2..4 codon sub-circuits
static constexpr uint32_t BATCH_N         = 64u; // 64 inputs per bit-sliced uint64_t eval

// Conserved Tile-Local Integer ATP Ledger (0-drift per tile & global)
static constexpr uint32_t INIT_ORG_E      = 1000u;
static constexpr uint32_t INIT_CHEMO_E    = 18000u;
static constexpr uint32_t TILE_E0         = INIT_CHEMO_E + W_PER_TILE * INIT_ORG_E; // 24,000 ATP
static constexpr uint64_t CHIP_E0         = (uint64_t)N_TILES * (uint64_t)TILE_E0;  // 58,368,000 ATP
static constexpr uint32_t BASAL_COST      = 16u;
static constexpr uint32_t CODE_RENT_STITCH= 2u;   // ATP per active non-NOP germline codon in Arm 3
static constexpr uint32_t MIN_ALIVE_E     = 120u;
static constexpr uint32_t E_CHILD         = 400u;
static constexpr uint32_t MAX_ORG_E       = 2400u;

// Evolution Schedule (Strictly Matched Evaluation Budgets — Stage-2 Spatial Confirmation)
static constexpr uint32_t G_TRAIN         = 600u; // Phase 1 on T0..T15 (11 Sleep cycles)
static constexpr uint32_t G_ADAPT         = 250u; // Phase 2A & 2B on H0..H15
static constexpr uint32_t SLEEP_PERIOD    = 50u;  // Wake-Sleep / Kirby period K = 50
static constexpr uint32_t ELITES_PER_ISL  = 16u;  // 16 x 16 = 256 elite corpus for Stitch

// ============================================================================
// 2. Deterministic Counter-Based PRNG (Division-Free Mix32 / SplitMix64)
// ============================================================================
static inline uint32_t mix32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x85ebca6bu;
    x ^= x >> 13;
    x *= 0xc2b2ae35u;
    x ^= x >> 16;
    return x;
}

static inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

// Reciprocal reduction preserves old modulo draws except in the incomplete
// top bucket. Rejection draws a fresh pseudorandom 32-bit word.
constexpr std::array<uint64_t, 153> reciprocals() {
    std::array<uint64_t, 153> values{};
    for (uint32_t i = 1; i < values.size(); ++i) values[i] = (1ULL << 32) / i;
    return values;
}
constexpr auto G_RECIPROCALS = reciprocals();

static inline uint32_t bounded_index(uint32_t value, uint32_t n, uint64_t range = 1ULL << 32) {
    const uint64_t reciprocal = G_RECIPROCALS[n];
    uint32_t last = static_cast<uint32_t>(range - 1);
    uint32_t rem = last - static_cast<uint32_t>((last * reciprocal) >> 32) * n;
    if (rem >= n) rem -= n;
    const uint64_t limit = range - (rem + 1 == n ? 0 : rem + 1);
    while (value >= limit) value = mix32(value ^ 0x53a9e4d1u) & last;
    uint32_t result = value - static_cast<uint32_t>((value * reciprocal) >> 32) * n;
    return result >= n ? result - n : result;
}

// GC-C2 1D spatial ring neighbor offset within 152-tile island (branch-only wrap, ZERO division!)
static inline uint32_t ring_neighbor_152(uint32_t local_t, int32_t delta) {
    int32_t x = (int32_t)local_t + delta;
    if (x < 0) x += (int32_t)TILES_PER_ISL;
    if (x >= (int32_t)TILES_PER_ISL) x -= (int32_t)TILES_PER_ISL;
    return (uint32_t)x;
}

// ============================================================================
// 3. Codon Layout & 512-Byte Shared GC-C2 Colony Library ROM
// ============================================================================
// Codon bit layout:
//   bits [4:0]   : op  (0..15 primitive, 16..31 CALL_LIB(op-16))
//   bits [6:5]   : dst (0..3)
//   bits [8:7]   : s1  (0..3)
//   bits [10:9]  : s2  (0..3)
//   bits [14:11] : imm (0..15)
static inline uint32_t pack_codon(uint32_t op, uint32_t dst, uint32_t s1, uint32_t s2, uint32_t imm) {
    return (op & 31u) | ((dst & 3u) << 5) | ((s1 & 3u) << 7) | ((s2 & 3u) << 9) | ((imm & 15u) << 11);
}
static inline uint32_t c_op(uint32_t c)  { return c & 31u; }
static inline uint32_t c_dst(uint32_t c) { return (c >> 5) & 3u; }
static inline uint32_t c_s1(uint32_t c)  { return (c >> 7) & 3u; }
static inline uint32_t c_s2(uint32_t c)  { return (c >> 9) & 3u; }
static inline uint32_t c_imm(uint32_t c) { return (c >> 11) & 15u; }

static constexpr uint32_t NOP_CODON = 0u;

struct LibEntry {
    uint32_t body[LIB_BODY_MAX]; // 16 B (2..4 codons in local frame f[0..3])
    uint8_t  len;                // 0 = empty, else 2..4
    uint8_t  depth;              // 1 = primitive-only body, 2 = calls depth-1 entry
    uint8_t  arity;              // 1 or 2 live inputs
    uint8_t  unrolled_ops;       // primitive op count (<= 16)
    uint32_t use_count;          // callers in elite corpus
    uint32_t sem_lo;             // 64-bit 256-point semantic search hash (lo)
    uint32_t sem_hi;             // 64-bit 256-point semantic search hash (hi)
};
static_assert(sizeof(LibEntry) == 32, "LibEntry must be exactly 32 bytes");

struct ColonyLibrary {
    LibEntry entries[LIB_MAX];
};
static_assert(sizeof(ColonyLibrary) == 512, "ColonyLibrary must be exactly 512 bytes (0.5 KiB)");
static_assert(sizeof(ColonyLibrary) <= 1024, "ColonyLibrary must fit inside 1 KiB GC-C2 SRAM ROM");

static inline uint64_t entry_sem_hash(const LibEntry &e) {
    return ((uint64_t)e.sem_hi << 32) | (uint64_t)e.sem_lo;
}
static inline void set_entry_sem_hash(LibEntry &e, uint64_t h) {
    e.sem_lo = (uint32_t)(h & 0xFFFFFFFFULL);
    e.sem_hi = (uint32_t)(h >> 32);
}

static inline uint32_t lib_active_count(const ColonyLibrary &lib) {
    uint32_t n = 0;
    for (uint32_t m = 0; m < LIB_MAX; ++m) if (lib.entries[m].len > 0) ++n;
    return n;
}

static uint64_t epoch_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

static std::string retain_rom(const ColonyLibrary &lib, const std::string &path) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&lib), sizeof(lib));
    out.close();
    if (!out) throw std::runtime_error("failed to retain frozen ROM");
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(&lib, sizeof(lib), hash);
    std::ostringstream hex;
    for (unsigned char byte : hash)
        hex << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(byte);
    return hex.str();
}

// ============================================================================
// 4. Scalar & 64-Way Bit-Sliced 4-Bit ALU (Exact Match, Zero Division)
// ============================================================================
struct Bits4 {
    uint64_t b[4];
};

static inline uint32_t popc4_scalar(uint32_t v) {
    v &= 0xFu;
    v = v - ((v >> 1) & 5u);
    return (v & 3u) + ((v >> 2) & 3u);
}

static inline uint32_t rol1_4(uint32_t x) { return ((x << 1) | (x >> 3)) & 0xFu; }
static inline uint32_t ror1_4(uint32_t x) { return ((x >> 1) | (x << 3)) & 0xFu; }
static inline uint32_t swap2_4(uint32_t x) { return ((x & 3u) << 2) | ((x >> 2) & 3u); }

static inline uint32_t exec_prim_scalar(uint32_t op, uint32_t a, uint32_t b, uint32_t imm, uint32_t old_dst) {
    a &= 0xFu; b &= 0xFu; imm &= 0xFu;
    switch (op) {
        case 0u:  return old_dst & 0xFu;
        case 1u:  return a ^ b;
        case 2u:  return a & b;
        case 3u:  return a | b;
        case 4u:  return a & (~b & 0xFu);
        case 5u:  return (a + b) & 0xFu;
        case 6u:  return (a - b) & 0xFu;
        case 7u:  return a ^ imm;
        case 8u:  return rol1_4(a);
        case 9u:  return ror1_4(a);
        case 10u: return swap2_4(a);
        case 11u: return popc4_scalar(a);
        case 12u: return (a + imm) & 0xFu;
        case 13u: return (b & 1u) ? a : imm;
        case 14u: return (a < b) ? a : b;
        case 15u: return (a > b) ? a : b;
        default:  return old_dst & 0xFu;
    }
}

static inline Bits4 exec_prim_bits4(uint32_t op, const Bits4 &a, const Bits4 &b, uint32_t imm, const Bits4 &old_dst) {
    Bits4 r;
    switch (op) {
        case 0u:
            return old_dst;
        case 1u:
            for (int k = 0; k < 4; ++k) r.b[k] = a.b[k] ^ b.b[k];
            return r;
        case 2u:
            for (int k = 0; k < 4; ++k) r.b[k] = a.b[k] & b.b[k];
            return r;
        case 3u:
            for (int k = 0; k < 4; ++k) r.b[k] = a.b[k] | b.b[k];
            return r;
        case 4u:
            for (int k = 0; k < 4; ++k) r.b[k] = a.b[k] & ~b.b[k];
            return r;
        case 5u: { // ADD4
            uint64_t c = 0ULL;
            for (int k = 0; k < 4; ++k) {
                uint64_t x = a.b[k] ^ b.b[k];
                r.b[k] = x ^ c;
                c = (a.b[k] & b.b[k]) | (c & x);
            }
            return r;
        }
        case 6u: { // SUB4: a + (~b) + 1
            uint64_t c = ~0ULL;
            for (int k = 0; k < 4; ++k) {
                uint64_t nb = ~b.b[k];
                uint64_t x = a.b[k] ^ nb;
                r.b[k] = x ^ c;
                c = (a.b[k] & nb) | (c & x);
            }
            return r;
        }
        case 7u: // XORI
            for (int k = 0; k < 4; ++k) r.b[k] = ((imm >> k) & 1u) ? ~a.b[k] : a.b[k];
            return r;
        case 8u: // ROL1
            r.b[0] = a.b[3]; r.b[1] = a.b[0]; r.b[2] = a.b[1]; r.b[3] = a.b[2];
            return r;
        case 9u: // ROR1
            r.b[0] = a.b[1]; r.b[1] = a.b[2]; r.b[2] = a.b[3]; r.b[3] = a.b[0];
            return r;
        case 10u: // SWAP2
            r.b[0] = a.b[2]; r.b[1] = a.b[3]; r.b[2] = a.b[0]; r.b[3] = a.b[1];
            return r;
        case 11u: { // POPC4
            uint64_t s01 = a.b[0] ^ a.b[1], c01 = a.b[0] & a.b[1];
            uint64_t s23 = a.b[2] ^ a.b[3], c23 = a.b[2] & a.b[3];
            r.b[0] = s01 ^ s23;
            uint64_t c1 = s01 & s23;
            uint64_t t1 = c01 ^ c23;
            r.b[1] = t1 ^ c1;
            r.b[2] = (c01 & c23) | (c1 & t1);
            r.b[3] = 0ULL;
            return r;
        }
        case 12u: { // ADDI
            uint64_t c = 0ULL;
            for (int k = 0; k < 4; ++k) {
                uint64_t mb = ((imm >> k) & 1u) ? ~0ULL : 0ULL;
                uint64_t x = a.b[k] ^ mb;
                r.b[k] = x ^ c;
                c = (a.b[k] & mb) | (c & x);
            }
            return r;
        }
        case 13u: { // MUX_LSB
            uint64_t sel = b.b[0];
            for (int k = 0; k < 4; ++k) {
                uint64_t mb = ((imm >> k) & 1u) ? ~0ULL : 0ULL;
                r.b[k] = (sel & a.b[k]) | (~sel & mb);
            }
            return r;
        }
        case 14u: // MIN4
        case 15u: { // MAX4
            uint64_t c = ~0ULL;
            for (int k = 0; k < 4; ++k) {
                uint64_t nb = ~b.b[k];
                uint64_t x = a.b[k] ^ nb;
                c = (a.b[k] & nb) | (c & x);
            }
            uint64_t lt = ~c; // a < b iff carry-out == 0
            if (op == 14u) {
                for (int k = 0; k < 4; ++k) r.b[k] = (lt & a.b[k]) | (~lt & b.b[k]);
            } else {
                for (int k = 0; k < 4; ++k) r.b[k] = (lt & b.b[k]) | (~lt & a.b[k]);
            }
            return r;
        }
        default:
            return old_dst;
    }
}

static inline Bits4 eval_lib_entry_bits4(const ColonyLibrary &lib, uint32_t m, const Bits4 &arg0, const Bits4 &arg1, int call_depth) {
    const LibEntry &e = lib.entries[m];
    if (e.len == 0u || call_depth > 2) return arg0;
    Bits4 f[4];
    f[0] = arg0;
    f[1] = arg1;
    f[2] = {0ULL, 0ULL, 0ULL, 0ULL};
    f[3] = {0ULL, 0ULL, 0ULL, 0ULL};
    for (uint32_t i = 0; i < e.len; ++i) {
        uint32_t c = e.body[i];
        uint32_t op = c_op(c);
        uint32_t dst = c_dst(c);
        uint32_t s1 = c_s1(c);
        uint32_t s2 = c_s2(c);
        if (op < N_PRIM_OPS) {
            f[dst] = exec_prim_bits4(op, f[s1], f[s2], c_imm(c), f[dst]);
        } else {
            uint32_t cm = op - N_PRIM_OPS;
            if (cm < LIB_MAX && lib.entries[cm].len > 0 && call_depth < 2) {
                f[dst] = eval_lib_entry_bits4(lib, cm, f[s1], f[s2], call_depth + 1);
            }
        }
    }
    return f[0];
}

static inline Bits4 eval_genome_bits4(const uint32_t genome[L_MAX], const ColonyLibrary *lib,
                                      const Bits4 &A, const Bits4 &B, const Bits4 &C) {
    Bits4 r[4];
    r[0] = A;
    r[1] = B;
    r[2] = C;
    r[3] = {0ULL, 0ULL, 0ULL, 0ULL};
    for (uint32_t i = 0; i < L_MAX; ++i) {
        uint32_t c = genome[i];
        uint32_t op = c_op(c);
        if (op == 0u) continue;
        uint32_t dst = c_dst(c);
        uint32_t s1 = c_s1(c);
        uint32_t s2 = c_s2(c);
        if (op < N_PRIM_OPS) {
            r[dst] = exec_prim_bits4(op, r[s1], r[s2], c_imm(c), r[dst]);
        } else if (lib != nullptr) {
            uint32_t m = op - N_PRIM_OPS;
            if (m < LIB_MAX && lib->entries[m].len > 0u) {
                r[dst] = eval_lib_entry_bits4(*lib, m, r[s1], r[s2], 1);
            }
        }
    }
    return r[0];
}

static inline uint32_t eval_lib_entry_scalar(const ColonyLibrary &lib, uint32_t m, uint32_t a0, uint32_t a1, int call_depth) {
    const LibEntry &e = lib.entries[m];
    if (e.len == 0u || call_depth > 2) return a0 & 0xFu;
    uint32_t f[4] = { a0 & 0xFu, a1 & 0xFu, 0u, 0u };
    for (uint32_t i = 0; i < e.len; ++i) {
        uint32_t c = e.body[i];
        uint32_t op = c_op(c);
        uint32_t dst = c_dst(c);
        uint32_t s1 = c_s1(c);
        uint32_t s2 = c_s2(c);
        if (op < N_PRIM_OPS) {
            f[dst] = exec_prim_scalar(op, f[s1], f[s2], c_imm(c), f[dst]);
        } else {
            uint32_t cm = op - N_PRIM_OPS;
            if (cm < LIB_MAX && lib.entries[cm].len > 0 && call_depth < 2) {
                f[dst] = eval_lib_entry_scalar(lib, cm, f[s1], f[s2], call_depth + 1);
            }
        }
    }
    return f[0] & 0xFu;
}

static inline uint32_t eval_genome_scalar(const uint32_t genome[L_MAX], const ColonyLibrary *lib,
                                          uint32_t A, uint32_t B, uint32_t C) {
    uint32_t r[4] = { A & 0xFu, B & 0xFu, C & 0xFu, 0u };
    for (uint32_t i = 0; i < L_MAX; ++i) {
        uint32_t c = genome[i];
        uint32_t op = c_op(c);
        if (op == 0u) continue;
        uint32_t dst = c_dst(c);
        uint32_t s1 = c_s1(c);
        uint32_t s2 = c_s2(c);
        if (op < N_PRIM_OPS) {
            r[dst] = exec_prim_scalar(op, r[s1], r[s2], c_imm(c), r[dst]);
        } else if (lib != nullptr) {
            uint32_t m = op - N_PRIM_OPS;
            if (m < LIB_MAX && lib->entries[m].len > 0u) {
                r[dst] = eval_lib_entry_scalar(*lib, m, r[s1], r[s2], 1);
            }
        }
    }
    return r[0] & 0xFu;
}

// ============================================================================
// 5. Six Latent Building Blocks & 32 Compositional Tasks (16 Train + 16 Held-Out)
// ============================================================================
static inline uint32_t B0(uint32_t x, uint32_t y) { return ((x & y) + rol1_4(x)) & 0xFu; }
static inline uint32_t B1(uint32_t x, uint32_t y) { return (swap2_4(x) + (x | y)) & 0xFu; }
static inline uint32_t B2(uint32_t x, uint32_t y) { return (ror1_4(x) + (x ^ y)) & 0xFu; }
static inline uint32_t B3(uint32_t x, uint32_t y) { return ((x & (~y & 0xFu)) + swap2_4(x)) & 0xFu; }
static inline uint32_t B4(uint32_t x, uint32_t y) { return ((x + popc4_scalar(y)) ^ swap2_4(y)) & 0xFu; }
static inline uint32_t B5(uint32_t x, uint32_t y) { return rol1_4(((x | y) + ror1_4(y)) & 0xFu); }

static inline uint32_t eval_train_task_scalar(uint32_t tid, uint32_t A, uint32_t B, uint32_t C) {
    switch (tid) {
        case 0:  return B0(A, B);
        case 1:  return B1(B, C);
        case 2:  return B2(A, C);
        case 3:  return B3(B, A);
        case 4:  return B4(A, B);
        case 5:  return B5(C, B);
        case 6:  return B0(B1(A, B), C);
        case 7:  return B2(B0(A, B), C);
        case 8:  return B3(A, B2(B, C));
        case 9:  return B1(B3(A, C), B);
        case 10: return B4(B0(B, C), A);
        case 11: return B5(B2(A, B), C);
        case 12: return B0(B1(A, B), B2(B, C));
        case 13: return B3(B0(A, C), B4(B, A));
        case 14: return B2(B5(A, B), B1(C, A));
        case 15: return B4(B3(A, B), B5(B, C));
        default: return 0u;
    }
}

static inline uint32_t eval_heldout_task_scalar(uint32_t hid, uint32_t A, uint32_t B, uint32_t C) {
    switch (hid) {
        case 0:  return B1(B0(A, C), B);
        case 1:  return B0(B2(B, C), A);
        case 2:  return B2(B3(A, B), C);
        case 3:  return B3(B1(B, C), A);
        case 4:  return B0(B4(A, C), B);
        case 5:  return B2(B5(B, C), A);
        case 6:  return B4(B1(A, B), C);
        case 7:  return B5(B3(A, C), B);
        case 8:  return B1(B0(A, B), B3(B, C));
        case 9:  return B2(B1(A, C), B0(B, C));
        case 10: return B3(B2(A, B), B1(A, C));
        case 11: return B0(B3(A, B), B4(C, A));
        case 12: return B1(B4(A, B), B2(C, B));
        case 13: return B4(B2(A, C), B0(B, A));
        case 14: return B5(B0(A, B), B1(B, C));
        case 15: return B5(B4(A, C), B3(B, A));
        default: return 0u;
    }
}

struct TaskBatch {
    Bits4 train_A, train_B, train_C, train_Y; // 64 train inputs
    Bits4 test_A,  test_B,  test_C,  test_Y;  // 64 disjoint sealed test inputs
};

static TaskBatch build_task_batch(uint32_t seed, uint32_t id, bool is_heldout, bool label_shuffle) {
    TaskBatch tb{};
    // Draw 128 distinct inputs from [0..4095] via permutation of 4096 using Fisher-Yates / SplitMix64
    std::array<uint16_t, 4096> idx;
    for (uint16_t i = 0; i < 4096; ++i) idx[i] = i;
    uint64_t st = splitmix64(((uint64_t)seed << 32) ^ (is_heldout ? 0xBEEF0000ULL : 0xCAFE0000ULL) ^ id);
    for (uint32_t i = 0; i < 128; ++i) {
        st = splitmix64(st);
        uint32_t j = i + (uint32_t)(st % (4096u - i));
        std::swap(idx[i], idx[j]);
    }
    std::array<uint16_t, 4096> labels;
    if (label_shuffle) {
        std::iota(labels.begin(), labels.end(), 0u);
        uint64_t perm = splitmix64((uint64_t(seed) << 32) ^ (uint64_t(is_heldout) << 20) ^ id ^ 0x99a13a0dULL);
        for (unsigned i = 4095; i > 0; --i) {
            const uint64_t divisor = i + 1;
            const uint64_t reject_below = (uint64_t(0) - divisor) % divisor;
            do { perm = splitmix64(perm); } while (perm < reject_below);
            std::swap(labels[i], labels[perm % divisor]);
        }
    }
    std::array<bool, 4096> used{};
    for (unsigned i = 0; i < 128; ++i) {
        if (used[idx[i]]) throw std::runtime_error("task train/sealed input overlap");
        used[idx[i]] = true;
    }
    auto eval_y = [&](uint32_t x12) -> uint32_t {
        if (label_shuffle) x12 = labels[x12];
        uint32_t A = x12 & 0xFu;
        uint32_t B = (x12 >> 4) & 0xFu;
        uint32_t C = (x12 >> 8) & 0xFu;
        return is_heldout ? eval_heldout_task_scalar(id, A, B, C)
                          : eval_train_task_scalar(id, A, B, C);
    };
    for (uint32_t i = 0; i < 64; ++i) {
        uint32_t xtr = idx[i];
        uint32_t Atr = xtr & 0xFu, Btr = (xtr >> 4) & 0xFu, Ctr = (xtr >> 8) & 0xFu;
        uint32_t Ytr = eval_y(xtr);
        uint32_t xte = idx[64 + i];
        uint32_t Ate = xte & 0xFu, Bte = (xte >> 4) & 0xFu, Cte = (xte >> 8) & 0xFu;
        uint32_t Yte = eval_y(xte);
        for (int k = 0; k < 4; ++k) {
            if ((Atr >> k) & 1u) tb.train_A.b[k] |= (1ULL << i);
            if ((Btr >> k) & 1u) tb.train_B.b[k] |= (1ULL << i);
            if ((Ctr >> k) & 1u) tb.train_C.b[k] |= (1ULL << i);
            if ((Ytr >> k) & 1u) tb.train_Y.b[k] |= (1ULL << i);
            if ((Ate >> k) & 1u) tb.test_A.b[k]  |= (1ULL << i);
            if ((Bte >> k) & 1u) tb.test_B.b[k]  |= (1ULL << i);
            if ((Cte >> k) & 1u) tb.test_C.b[k]  |= (1ULL << i);
            if ((Yte >> k) & 1u) tb.test_Y.b[k]  |= (1ULL << i);
        }
    }
    return tb;
}

// ============================================================================
// 6. Semantic Truth-Table Hashing (256 Pairs (f0, f1) -> 64-bit Hash, ZERO Task Oracle!)
// ============================================================================
struct Grid256 {
    Bits4 f0[4];
    Bits4 f1[4];
};

static Grid256 make_grid256() {
    Grid256 g{};
    for (uint32_t chunk = 0; chunk < 4; ++chunk) {
        for (uint32_t lane = 0; lane < 64; ++lane) {
            uint32_t idx = chunk * 64 + lane;
            uint32_t x = idx & 0xFu;
            uint32_t y = (idx >> 4) & 0xFu;
            for (int k = 0; k < 4; ++k) {
                if ((x >> k) & 1u) g.f0[chunk].b[k] |= (1ULL << lane);
                if ((y >> k) & 1u) g.f1[chunk].b[k] |= (1ULL << lane);
            }
        }
    }
    return g;
}

static const Grid256 G_GRID256 = make_grid256();

static inline uint64_t hash_tt_chunks(const Bits4 out[4]) {
    uint64_t h = 0x517cc1b727220a95ULL;
    for (int c = 0; c < 4; ++c) {
        for (int k = 0; k < 4; ++k) {
            h = splitmix64(h ^ (out[c].b[k] + (uint64_t)(c * 4 + k) * 0x9e3779b97f4a7c15ULL));
        }
    }
    return h;
}

static uint64_t semantic_body_calls = 0;

static std::array<Bits4, 4> body_truth_table(const uint32_t body[LIB_BODY_MAX], uint32_t len,
                                      const ColonyLibrary *lib, bool swap_args) {
    ++semantic_body_calls;
    std::array<Bits4, 4> out{};
    for (int c = 0; c < 4; ++c) {
        Bits4 f[4];
        f[0] = swap_args ? G_GRID256.f1[c] : G_GRID256.f0[c];
        f[1] = swap_args ? G_GRID256.f0[c] : G_GRID256.f1[c];
        f[2] = {0ULL, 0ULL, 0ULL, 0ULL};
        f[3] = {0ULL, 0ULL, 0ULL, 0ULL};
        for (uint32_t i = 0; i < len; ++i) {
            uint32_t cd = body[i];
            uint32_t op = c_op(cd);
            uint32_t dst = c_dst(cd);
            uint32_t s1 = c_s1(cd);
            uint32_t s2 = c_s2(cd);
            if (op < N_PRIM_OPS) {
                f[dst] = exec_prim_bits4(op, f[s1], f[s2], c_imm(cd), f[dst]);
            } else if (lib != nullptr) {
                uint32_t cm = op - N_PRIM_OPS;
                if (cm < LIB_MAX && lib->entries[cm].len > 0) {
                    f[dst] = eval_lib_entry_bits4(*lib, cm, f[s1], f[s2], 1);
                }
            }
        }
        out[c] = f[0];
    }
    return out;
}

static uint64_t compute_body_sem_hash(const uint32_t *body, uint32_t len,
                                      const ColonyLibrary *lib, bool swapped) {
    return hash_tt_chunks(body_truth_table(body, len, lib, swapped).data());
}

static bool same_bits(const Bits4 &a, const Bits4 &b) {
    for (size_t bit = 0; bit < 4; ++bit) if (a.b[bit] != b.b[bit]) return false;
    return true;
}

static bool same_body(const uint32_t *a, uint32_t alen, const uint32_t *b, uint32_t blen,
                      const ColonyLibrary &lib) {
    const auto left = body_truth_table(a, alen, &lib, false);
    const auto right = body_truth_table(b, blen, &lib, false);
    return std::equal(left.begin(), left.end(), right.begin(), same_bits);
}

struct FullInputs {
    Bits4 a{}, b{}, c{};
};

static const auto G_FULL_INPUTS = [] {
    std::array<FullInputs, 64> grid{};
    for (unsigned x = 0; x < 4096; ++x) {
        auto &chunk = grid[x / 64];
        for (unsigned bit = 0; bit < 4; ++bit) {
            const auto lane = 1ULL << (x & 63);
            if (x & (1u << bit)) chunk.a.b[bit] |= lane;
            if (x & (1u << (bit + 4))) chunk.b.b[bit] |= lane;
            if (x & (1u << (bit + 8))) chunk.c.b[bit] |= lane;
        }
    }
    return grid;
}();

struct RewriteAudit {
    uint64_t substitutions = 0;
    uint64_t compact_calls = 0;
    uint64_t compact_changes = 0;
    uint64_t dce_changes = 0;
    uint64_t checks = 0;
    uint64_t bit_diffs = 0;

    void check(const uint32_t *before, const uint32_t *after, const ColonyLibrary &lib) {
        ++checks;
        for (const auto &chunk : G_FULL_INPUTS) {
            const auto left = eval_genome_bits4(before, &lib, chunk.a, chunk.b, chunk.c);
            const auto right = eval_genome_bits4(after, &lib, chunk.a, chunk.b, chunk.c);
            for (int bit = 0; bit < 4; ++bit)
                bit_diffs += __builtin_popcountll(left.b[bit] ^ right.b[bit]);
        }
        if (bit_diffs) throw std::runtime_error("nonzero full-domain rewrite bit differences");
    }
};

static std::unordered_set<uint64_t> build_trivial_sem_hashes() {
    std::unordered_set<uint64_t> S;
    // Constants 0..15
    for (uint32_t val = 0; val < 16; ++val) {
        Bits4 out[4];
        for (int c = 0; c < 4; ++c) {
            for (int k = 0; k < 4; ++k) out[c].b[k] = ((val >> k) & 1u) ? ~0ULL : 0ULL;
        }
        S.insert(hash_tt_chunks(out));
    }
    // Identities f0, f1
    S.insert(hash_tt_chunks(G_GRID256.f0));
    S.insert(hash_tt_chunks(G_GRID256.f1));
    // All single primitive ops with inputs from {f0, f1, 0} and any imm 0..15
    uint32_t body[LIB_BODY_MAX] = {0, 0, 0, 0};
    for (uint32_t op = 1; op < N_PRIM_OPS; ++op) {
        for (uint32_t s1 = 0; s1 < 3; ++s1) {
            for (uint32_t s2 = 0; s2 < 3; ++s2) {
                uint32_t imm_max = (op == 7u || op == 12u || op == 13u) ? 16u : 1u;
                for (uint32_t imm = 0; imm < imm_max; ++imm) {
                    body[0] = pack_codon(op, 0u, s1, s2, imm);
                    S.insert(compute_body_sem_hash(body, 1u, nullptr, false));
                    S.insert(compute_body_sem_hash(body, 1u, nullptr, true));
                }
            }
        }
    }
    return S;
}

static const std::unordered_set<uint64_t> G_TRIVIAL_HASHES = build_trivial_sem_hashes();

// Exact semantic hashes of the 6 ground-truth latent building blocks (diagnostics ONLY; NEVER used by Stitch!)
static std::array<uint64_t, 6> compute_ground_truth_block_hashes() {
    std::array<uint64_t, 6> hs{};
    for (int bid = 0; bid < 6; ++bid) {
        Bits4 out[4], out_sw[4];
        for (int c = 0; c < 4; ++c) {
            out[c] = {0,0,0,0};
            out_sw[c] = {0,0,0,0};
            for (int lane = 0; lane < 64; ++lane) {
                uint32_t idx = c * 64 + lane;
                uint32_t x = idx & 0xFu, y = (idx >> 4) & 0xFu;
                uint32_t v = 0, vsw = 0;
                if (bid == 0) { v = B0(x, y); vsw = B0(y, x); }
                else if (bid == 1) { v = B1(x, y); vsw = B1(y, x); }
                else if (bid == 2) { v = B2(x, y); vsw = B2(y, x); }
                else if (bid == 3) { v = B3(x, y); vsw = B3(y, x); }
                else if (bid == 4) { v = B4(x, y); vsw = B4(y, x); }
                else if (bid == 5) { v = B5(x, y); vsw = B5(y, x); }
                for (int k = 0; k < 4; ++k) {
                    if ((v >> k) & 1u) out[c].b[k] |= (1ULL << lane);
                    if ((vsw >> k) & 1u) out_sw[c].b[k] |= (1ULL << lane);
                }
            }
        }
        uint64_t h1 = hash_tt_chunks(out);
        uint64_t h2 = hash_tt_chunks(out_sw);
        hs[bid] = std::min(h1, h2);
    }
    return hs;
}


// ============================================================================
// 7. Register Read/Write Liveness & Semantic Stitch Anti-Unification Engine
// ============================================================================
static inline uint32_t codon_read_mask(uint32_t c, const ColonyLibrary *lib) {
    uint32_t op = c_op(c);
    if (op == 0u) return 0u;
    uint32_t s1 = c_s1(c), s2 = c_s2(c);
    if (op < N_PRIM_OPS) {
        if (op == 7u || op == 8u || op == 9u || op == 10u || op == 11u || op == 12u) {
            return (1u << s1);
        }
        return (1u << s1) | (1u << s2);
    }
    if (lib != nullptr) {
        uint32_t m = op - N_PRIM_OPS;
        if (m < LIB_MAX && lib->entries[m].len > 0) {
            return (lib->entries[m].arity >= 2u) ? ((1u << s1) | (1u << s2)) : (1u << s1);
        }
    }
    return 0u;
}

static inline uint32_t codon_unrolled_ops(uint32_t c, const ColonyLibrary *lib) {
    uint32_t op = c_op(c);
    if (op == 0u) return 0u;
    if (op < N_PRIM_OPS) return 1u;
    if (lib != nullptr) {
        uint32_t m = op - N_PRIM_OPS;
        if (m < LIB_MAX && lib->entries[m].len > 0) return lib->entries[m].unrolled_ops;
    }
    return 0u;
}

static inline uint32_t codon_depth(uint32_t c, const ColonyLibrary *lib) {
    uint32_t op = c_op(c);
    if (op == 0u) return 0u;
    if (op < N_PRIM_OPS) return 0u;
    if (lib != nullptr) {
        uint32_t m = op - N_PRIM_OPS;
        if (m < LIB_MAX && lib->entries[m].len > 0) return lib->entries[m].depth;
    }
    return 0u;
}

struct WindowExtract {
    bool     valid = false;
    uint32_t body[LIB_BODY_MAX] = {0,0,0,0};
    uint8_t  len = 0;
    uint8_t  depth = 1;
    uint8_t  arity = 1;
    uint8_t  unrolled_ops = 0;
    uint8_t  call_dst = 0;
    uint8_t  call_s1 = 0;
    uint8_t  call_s2 = 0;
    uint64_t sem_hash = 0;
};

static WindowExtract extract_window(const uint32_t g[L_MAX], uint32_t start, uint32_t wlen,
                                    const ColonyLibrary *lib, bool allow_depth2) {
    WindowExtract we;
    if (start + wlen > L_MAX || wlen < 2u || wlen > LIB_BODY_MAX) return we;

    uint32_t written_mask = 0u;
    uint32_t live_in[4] = {0, 0, 0, 0};
    uint32_t n_in = 0u;
    uint32_t max_child_depth = 0u;
    uint32_t total_ops = 0u;

    for (uint32_t k = 0; k < wlen; ++k) {
        uint32_t c = g[start + k];
        uint32_t op = c_op(c);
        if (op == 0u) return we; // no NOPs inside candidate window
        uint32_t cd = codon_depth(c, lib);
        if (cd > max_child_depth) max_child_depth = cd;
        if (!allow_depth2 && cd >= 1u) return we;
        if (cd >= 2u) return we; // strictly depth <= 2 DAG!
        total_ops += codon_unrolled_ops(c, lib);
        if (total_ops > 12u) return we;

        uint32_t rmask = codon_read_mask(c, lib);
        for (uint32_t r = 0; r < 4; ++r) {
            if ((rmask & (1u << r)) && !(written_mask & (1u << r))) {
                bool seen = false;
                for (uint32_t j = 0; j < n_in; ++j) if (live_in[j] == r) { seen = true; break; }
                if (!seen) {
                    if (n_in >= 2u) return we; // strictly 1 or 2 live inputs!
                    live_in[n_in++] = r;
                }
            }
        }
        written_mask |= (1u << c_dst(c));
    }
    if (n_in == 0u) return we;

    uint32_t out_reg = c_dst(g[start + wlen - 1u]);

    // Exact backward liveness after window (guarantees 100% bit-exact output r[0] preservation!)
    uint32_t live_after = (1u << 0); // r[0] is program return value
    for (int j = (int)L_MAX - 1; j >= (int)(start + wlen); --j) {
        uint32_t c = g[j];
        if (c_op(c) == 0u) continue;
        if (live_after & (1u << c_dst(c))) {
            live_after &= ~(1u << c_dst(c));
            live_after |= codon_read_mask(c, lib);
        }
    }
    // Check that no side-effect register (written in window, != out_reg) is live after window
    uint32_t side_writes = written_mask & ~(1u << out_reg);
    if (side_writes & live_after) return we;

    // Alpha-rename registers into canonical frame f[0..3]
    int reg_map[4] = {-1, -1, -1, -1};
    reg_map[live_in[0]] = 0;
    if (n_in == 2u) reg_map[live_in[1]] = 1;
    int next_scratch = (n_in == 2u) ? 2 : 1;
    for (uint32_t r = 0; r < 4; ++r) {
        if (reg_map[r] == -1) reg_map[r] = next_scratch++;
    }

    uint32_t body[LIB_BODY_MAX] = {0, 0, 0, 0};
    for (uint32_t k = 0; k < wlen; ++k) {
        uint32_t c = g[start + k];
        uint32_t ndst = (k + 1u == wlen) ? 0u : (uint32_t)reg_map[c_dst(c)];
        uint32_t ns1  = (uint32_t)reg_map[c_s1(c)];
        uint32_t ns2  = (uint32_t)reg_map[c_s2(c)];
        body[k] = pack_codon(c_op(c), ndst, ns1, ns2, c_imm(c));
    }

    // Exact 256-point semantic truth table hash + commutative (f0, f1) canonicalization
    uint64_t h_norm = compute_body_sem_hash(body, wlen, lib, false);
    if (G_TRIVIAL_HASHES.count(h_norm)) return we;

    uint32_t call_s1 = live_in[0];
    uint32_t call_s2 = (n_in == 2u) ? live_in[1] : live_in[0];
    uint64_t h_canon = h_norm;

    if (n_in == 2u) {
        uint64_t h_swap = compute_body_sem_hash(body, wlen, lib, true);
        if (G_TRIVIAL_HASHES.count(h_swap)) return we;
        if (h_swap < h_norm) {
            // Swap f[0] <-> f[1] inside body AND swap call_s1 <-> call_s2!
            // Careful: last codon must still write f[0] (return register)!
            // Wait: if an earlier codon wrote f[0] and later codon reads it, swap ALL reg refs 0<->1
            // EXCEPT keep last codon's dst == 0!
            for (uint32_t k = 0; k < wlen; ++k) {
                uint32_t c = body[k];
                uint32_t d = c_dst(c), s1 = c_s1(c), s2 = c_s2(c);
                auto sw01 = [](uint32_t r) { return (r == 0u) ? 1u : ((r == 1u) ? 0u : r); };
                uint32_t nd = (k + 1u == wlen) ? 0u : sw01(d);
                body[k] = pack_codon(c_op(c), nd, sw01(s1), sw01(s2), c_imm(c));
            }
            std::swap(call_s1, call_s2);
            h_canon = h_swap;
        }
    }

    we.valid = true;
    for (uint32_t k = 0; k < wlen; ++k) we.body[k] = body[k];
    we.len = (uint8_t)wlen;
    we.depth = (uint8_t)(max_child_depth + 1u);
    we.arity = (uint8_t)n_in;
    we.unrolled_ops = (uint8_t)total_ops;
    we.call_dst = (uint8_t)out_reg;
    we.call_s1 = (uint8_t)call_s1;
    we.call_s2 = (uint8_t)call_s2;
    we.sem_hash = h_canon;
    return we;
}

// Compact NOPs out of a genome while keeping exact functional semantics
static void compact_genome(uint32_t g[L_MAX], const ColonyLibrary &lib, RewriteAudit &audit) {
    ++audit.compact_calls;
    uint32_t before[L_MAX];
    std::memcpy(before, g, sizeof(before));
    uint32_t w = 0;
    for (uint32_t i = 0; i < L_MAX; ++i) {
        if (c_op(g[i]) != 0u) g[w++] = g[i];
    }
    while (w < L_MAX) g[w++] = NOP_CODON;
    // Byte-identical no-ops have identical evaluation by construction.
    if (std::memcmp(before, g, sizeof(before)) != 0) {
        ++audit.compact_changes;
        audit.check(before, g, lib);
    }
}

// Exact syntactic Dead-Code Elimination (backward liveness from r[0], ZERO task oracle calls, 100% bit-exact!)
static inline void dce_genome(uint32_t g[L_MAX], const ColonyLibrary *lib) {
    uint32_t live = (1u << 0); // r[0] is program return value
    for (int i = (int)L_MAX - 1; i >= 0; --i) {
        uint32_t c = g[i];
        if (c_op(c) == 0u) continue;
        uint32_t d = c_dst(c);
        if (live & (1u << d)) {
            live &= ~(1u << d);
            live |= codon_read_mask(c, lib);
        } else {
            g[i] = NOP_CODON;
        }
    }
}

static void checked_dce(uint32_t g[L_MAX], const ColonyLibrary &lib, RewriteAudit &audit) {
    uint32_t before[L_MAX];
    std::memcpy(before, g, sizeof(before));
    dce_genome(g, &lib);
    if (std::memcmp(before, g, sizeof(before)) != 0) {
        ++audit.dce_changes;
        audit.check(before, g, lib);
    }
    compact_genome(g, lib, audit);
}

// Rewrite a genome in-place using matching entries in `lib` (longest-window first, 100% bit-exact!)
static uint32_t rewrite_genome_with_lib(uint32_t g[L_MAX], const ColonyLibrary &lib,
                                        const std::unordered_map<uint64_t, uint32_t> &hash_to_slot,
                                        RewriteAudit &audit) {
    if (hash_to_slot.empty()) return 0u;
    uint32_t before[L_MAX];
    compact_genome(g, lib, audit);
    uint32_t rewrites = 0u;
    bool changed = true;
    int guard = 0;
    while (changed && guard++ < 6) {
        changed = false;
        for (uint32_t wlen = LIB_BODY_MAX; wlen >= 2u && !changed; --wlen) {
            for (uint32_t start = 0; start + wlen <= L_MAX; ++start) {
                if (c_op(g[start]) == 0u) break;
                WindowExtract we = extract_window(g, start, wlen, &lib, true);
                if (!we.valid) continue;
                auto it = hash_to_slot.find(we.sem_hash);
                if (it != hash_to_slot.end()) {
                    uint32_t slot = it->second;
                    const auto &entry = lib.entries[slot];
                    if (!same_body(we.body, we.len, entry.body, entry.len, lib))
                        throw std::runtime_error("matching semantic hash with unequal truth tables");
                    std::memcpy(before, g, sizeof(before));
                    g[start] = pack_codon(N_PRIM_OPS + slot, we.call_dst, we.call_s1, we.call_s2, 0u);
                    for (uint32_t k = 1; k < wlen; ++k) g[start + k] = NOP_CODON;
                    ++rewrites;
                    ++audit.substitutions;
                    audit.check(before, g, lib);
                    compact_genome(g, lib, audit);
                    changed = true;
                    break;
                }
            }
        }
    }
    return rewrites;
}

// Build a random valid non-trivial 2..4 codon library entry (for Arm 1 Random Macro Library)
static LibEntry sample_random_valid_entry(uint64_t &rng) {
    for (int tries = 0; tries < 2000; ++tries) {
        rng = splitmix64(rng);
        uint32_t wlen = 2u + (uint32_t)(rng % 3u); // uniform in {2, 3, 4}
        uint32_t body[LIB_BODY_MAX] = {0, 0, 0, 0};
        for (uint32_t k = 0; k < wlen; ++k) {
            rng = splitmix64(rng);
            uint32_t op = 1u + (uint32_t)(rng % (N_PRIM_OPS - 1u));
            uint32_t dst = (k + 1u == wlen) ? 0u : (uint32_t)((rng >> 8) & 3u);
            uint32_t s1  = (uint32_t)((rng >> 10) & 3u);
            uint32_t s2  = (uint32_t)((rng >> 12) & 3u);
            uint32_t imm = (uint32_t)((rng >> 14) & 15u);
            body[k] = pack_codon(op, dst, s1, s2, imm);
        }
        uint64_t h1 = compute_body_sem_hash(body, wlen, nullptr, false);
        if (G_TRIVIAL_HASHES.count(h1)) continue;
        uint64_t h2 = compute_body_sem_hash(body, wlen, nullptr, true);
        if (G_TRIVIAL_HASHES.count(h2)) continue;
        LibEntry e{};
        for (uint32_t k = 0; k < wlen; ++k) {
            const auto c = body[k];
            auto swap_arg = [](uint32_t reg) { return reg < 2 ? (reg ^ 1u) : reg; };
            e.body[k] = h2 < h1
                ? pack_codon(c_op(c), k + 1 == wlen ? 0 : swap_arg(c_dst(c)),
                             swap_arg(c_s1(c)), swap_arg(c_s2(c)), c_imm(c))
                : c;
        }
        e.len = (uint8_t)wlen;
        e.depth = 1u;
        e.arity = 2u;
        e.unrolled_ops = (uint8_t)wlen;
        e.use_count = 0u;
        set_entry_sem_hash(e, std::min(h1, h2));
        return e;
    }
    // Fallback deterministic non-trivial entry (never reached)
    LibEntry e{};
    e.body[0] = pack_codon(5u, 2u, 0u, 1u, 0u);
    e.body[1] = pack_codon(8u, 0u, 2u, 0u, 0u);
    e.len = 2u; e.depth = 1u; e.arity = 2u; e.unrolled_ops = 2u;
    set_entry_sem_hash(e, compute_body_sem_hash(e.body, 2u, nullptr, false));
    return e;
}

// ============================================================================
// 8. Organism, Tile, Colony State & Conserved Tile-Local ATP Transfers
// ============================================================================
struct Organism {
    uint32_t genome[L_MAX]; // 48 B
    uint32_t energy;        // conserved ATP
    uint32_t last_credit;   // last eval chance-subtracted credit [0..352]
    uint16_t age;
    uint16_t last_exact;    // exact matches out of 64 on train inputs
};

struct Tile {
    Organism org[W_PER_TILE];
    uint32_t chemo;
};

struct Colony {
    std::vector<Tile> tiles; // size N_TILES = 2,432
    ColonyLibrary lib{};
    uint64_t total_input_evals = 0;
    uint64_t max_tile_drift = 0;
    uint64_t max_global_drift = 0;
    uint64_t total_rewrites = 0;
    RewriteAudit audit;
    uint64_t fitness_invocations = 0;
    uint64_t teacher_label_comparisons = 0;
};

static inline uint32_t transfer_exact(uint32_t &src, uint32_t &dst, uint32_t amt) {
    uint32_t paid = (src >= amt) ? amt : src;
    src -= paid;
    dst += paid;
    return paid;
}

static inline uint32_t active_codons(const uint32_t g[L_MAX]) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < L_MAX; ++i) if (c_op(g[i]) != 0u) ++n;
    return n;
}

static inline void check_conservation(Colony &col) {
    uint64_t gsum = 0;
    for (uint32_t t = 0; t < N_TILES; ++t) {
        uint64_t tsum = col.tiles[t].chemo;
        for (uint32_t w = 0; w < W_PER_TILE; ++w) tsum += col.tiles[t].org[w].energy;
        uint64_t tdrift = (tsum >= TILE_E0) ? (tsum - TILE_E0) : (TILE_E0 - tsum);
        if (tdrift > col.max_tile_drift) col.max_tile_drift = tdrift;
        gsum += tsum;
    }
    uint64_t gdrift = (gsum >= CHIP_E0) ? (gsum - CHIP_E0) : (CHIP_E0 - gsum);
    if (gdrift > col.max_global_drift) col.max_global_drift = gdrift;
    if (col.max_tile_drift || col.max_global_drift) throw std::runtime_error("ATP conservation drift");
}

static inline uint32_t random_codon(uint32_t &rng, bool allow_lib, uint32_t active_lib_n, const ColonyLibrary &lib) {
    rng = mix32(rng);
    uint32_t dst = (rng >> 5) & 3u;
    uint32_t s1  = (rng >> 7) & 3u;
    uint32_t s2  = (rng >> 9) & 3u;
    uint32_t imm = (rng >> 11) & 15u;
    if (allow_lib && active_lib_n > 0u) {
        // 35% chance to pick an active library op, 65% primitive op (1..15 or NOP)
        uint32_t p = (rng >> 16) & 127u;
        if (p < 45u) {
            // Pick among active slots uniformly
            uint32_t pick = bounded_index(mix32(rng ^ 0xc4c274e1u), active_lib_n);
            for (uint32_t m = 0; m < LIB_MAX; ++m) {
                if (lib.entries[m].len > 0u && pick-- == 0u)
                    return pack_codon(N_PRIM_OPS + m, dst, s1, s2, 0u);
            }
            throw std::logic_error("active library count disagrees with slot contents");
        }
    }
    // Primitive op in 0..15 (12% NOP, 88% active primitive 1..15)
    uint32_t op = rng & 15u;
    if (op == 0u && ((rng >> 20) & 1u)) op = 1u + ((rng >> 21) & 15u);
    if (op >= N_PRIM_OPS) op = 1u + (op & 7u);
    return pack_codon(op, dst, s1, s2, imm);
}

static void init_colony_random(Colony &col, uint32_t seed, bool allow_lib) {
    col.tiles.assign(N_TILES, Tile{});
    uint32_t active_lib_n = allow_lib ? lib_active_count(col.lib) : 0u;
    for (uint32_t t = 0; t < N_TILES; ++t) {
        col.tiles[t].chemo = INIT_CHEMO_E;
        for (uint32_t w = 0; w < W_PER_TILE; ++w) {
            Organism &o = col.tiles[t].org[w];
            o.energy = INIT_ORG_E;
            o.last_credit = 0u;
            o.last_exact = 0u;
            o.age = 0u;
            uint32_t rng = mix32(seed ^ (t * 0x9e3779b1u) ^ (w * 0x85ebca6bu) ^ 0x13579bdfu);
            // Start with 3..6 active codons so evolution has clean room to grow/compress
            uint32_t init_len = 3u + (rng & 3u);
            for (uint32_t i = 0; i < L_MAX; ++i) {
                if (i < init_len) o.genome[i] = random_codon(rng, allow_lib, active_lib_n, col.lib);
                else o.genome[i] = NOP_CODON;
            }
        }
    }
    check_conservation(col);
}

static void mutate_genome_arm(uint32_t dst[L_MAX], const uint32_t src[L_MAX], uint32_t rng,
                              bool allow_lib, uint32_t active_lib_n, const ColonyLibrary &lib, RewriteAudit &audit) {
    for (uint32_t i = 0; i < L_MAX; ++i) dst[i] = src[i];
    compact_genome(dst, lib, audit);
    rng = mix32(rng);
    uint32_t n_mut = ((rng & 3u) == 0u) ? 2u : 1u; // 75% 1 mut, 25% 2 muts
    for (uint32_t m = 0; m < n_mut; ++m) {
        rng = mix32(rng ^ (0x9e3779b9u + m * 0x517cc1b7u));
        uint32_t ac = active_codons(dst);
        if (ac == 0u) {
            dst[0] = random_codon(rng, allow_lib, active_lib_n, lib);
            if (c_op(dst[0]) == 0u) dst[0] = pack_codon(1u, 0u, 0u, 1u, 0u);
            continue;
        }
        uint32_t mode = (rng >> 28) & 7u;
        if (mode < 4u) {
            // 50%: single field perturbation strictly inside active prefix [0, ac-1] (zero dead NOP waste!)
            uint32_t idx = bounded_index(rng >> 16, ac, 1ULL << 16);
            uint32_t c = dst[idx];
            uint32_t op = c_op(c), d = c_dst(c), s1 = c_s1(c), s2 = c_s2(c), imm = c_imm(c);
            uint32_t field = (rng >> 20) & 3u;
            if (field == 0u) {
                uint32_t nc = random_codon(rng, allow_lib, active_lib_n, lib);
                op = c_op(nc);
                if (op == 0u) op = 1u + ((rng >> 22) % (N_PRIM_OPS - 1u));
            } else if (field == 1u) {
                d = (rng >> 22) & 3u;
            } else if (field == 2u) {
                if ((rng >> 24) & 1u) s1 = (rng >> 22) & 3u;
                else s2 = (rng >> 22) & 3u;
            } else {
                imm = (rng >> 22) & 15u;
            }
            dst[idx] = pack_codon(op, d, s1, s2, imm);
        } else if (mode < 6u) {
            // 25%: replace active codon OR append new codon at end of active prefix (growth up to L_MAX)
            uint32_t span = (ac < L_MAX) ? (ac + 1u) : L_MAX;
            uint32_t idx = bounded_index(rng >> 16, span, 1ULL << 16);
            uint32_t nc = random_codon(rng, allow_lib, active_lib_n, lib);
            if (c_op(nc) == 0u) nc = pack_codon(1u + ((rng >> 22) % (N_PRIM_OPS - 1u)), (rng >> 5) & 3u, (rng >> 7) & 3u, (rng >> 9) & 3u, (rng >> 11) & 15u);
            dst[idx] = nc;
        } else if (mode == 6u) {
            // 12.5%: swap two active positions OR insert new codon inside active prefix
            if (((rng >> 25) & 1u) && ac >= 2u) {
                uint32_t idx1 = bounded_index(rng >> 16, ac, 1ULL << 16);
                uint32_t idx2 = bounded_index(rng >> 10, ac, 1ULL << 22);
                std::swap(dst[idx1], dst[idx2]);
            } else {
                uint32_t span = (ac < L_MAX) ? (ac + 1u) : L_MAX;
                uint32_t idx = bounded_index(rng >> 16, span, 1ULL << 16);
                for (int k = (int)L_MAX - 1; k > (int)idx; --k) dst[k] = dst[k - 1];
                uint32_t nc = random_codon(rng, allow_lib, active_lib_n, lib);
                if (c_op(nc) == 0u) nc = pack_codon(1u + ((rng >> 22) % (N_PRIM_OPS - 1u)), (rng >> 5) & 3u, (rng >> 7) & 3u, (rng >> 9) & 3u, (rng >> 11) & 15u);
                dst[idx] = nc;
            }
        } else {
            // 12.5%: prune an active codon to NOP and compact (only if ac > 1)
            if (ac > 1u) {
                uint32_t idx = bounded_index(rng >> 16, ac, 1ULL << 16);
                dst[idx] = NOP_CODON;
                compact_genome(dst, lib, audit);
            }
        }
    }
}

static void crossover_genomes(uint32_t dst[L_MAX], const uint32_t p1[L_MAX], const uint32_t p2[L_MAX], uint32_t rng) {
    uint32_t ac1 = active_codons(p1);
    uint32_t ac2 = active_codons(p2);
    if (ac1 < 2u || ac2 < 2u) {
        std::memcpy(dst, p1, L_MAX * sizeof(uint32_t));
        return;
    }
    uint32_t cut1 = 1u + bounded_index(mix32(rng), ac1);
    uint32_t cut2 = bounded_index(mix32(rng ^ 0x517cc1b7u), ac2);
    uint32_t w = 0u;
    for (uint32_t i = 0; i < cut1 && w < L_MAX; ++i) dst[w++] = p1[i];
    for (uint32_t i = cut2; i < ac2 && w < L_MAX; ++i) dst[w++] = p2[i];
    while (w < L_MAX) dst[w++] = NOP_CODON;
}

// ============================================================================
// 9. Exact Stitch Sleep Phase (Arm 3) & Random Macro Refresh (Arm 1)
// ============================================================================
struct StitchCandidate {
    uint32_t body[LIB_BODY_MAX];
    uint8_t  len;
    uint8_t  depth;
    uint8_t  arity;
    uint8_t  unrolled_ops;
    uint64_t sem_hash;
    uint32_t occ_count;
    uint32_t island_mask;
    int32_t  mdl_gain;
};

static void run_stitch_sleep(Colony &col, uint32_t /*seed*/, uint32_t /*gen*/) {
    // Step 1: Collect top ELITES_PER_ISL MASTERED frontier organisms per island (last_exact >= 48/64 = 75%!)
    // DreamCoder/Stitch frontier rule: NEVER pollute the 1 KiB Colony Library with unsolved random junk!
    struct EliteCopy {
        uint32_t g[L_MAX];
        uint32_t island;
        uint32_t credit;
    };
    std::vector<EliteCopy> elites;
    elites.reserve(N_ISLANDS * ELITES_PER_ISL);

    for (uint32_t isl = 0; isl < N_ISLANDS; ++isl) {
        std::vector<std::pair<uint32_t, std::pair<uint32_t, uint32_t>>> ranked;
        ranked.reserve(ORG_PER_ISL);
        uint32_t t0 = isl * TILES_PER_ISL;
        for (uint32_t dt = 0; dt < TILES_PER_ISL; ++dt) {
            uint32_t t = t0 + dt;
            for (uint32_t w = 0; w < W_PER_TILE; ++w) {
                const Organism &o = col.tiles[t].org[w];
                if (o.energy >= MIN_ALIVE_E && o.last_exact >= 48u) {
                    // Prefer highest-exact and shortest mastered programs
                    uint32_t score = (uint32_t)o.last_exact * 64u + o.last_credit * 4u;
                    uint32_t ac = active_codons(o.genome);
                    score = (score > ac * 16u) ? (score - ac * 16u) : 0u;
                    ranked.push_back({score, {t, w}});
                }
            }
        }
        std::sort(ranked.begin(), ranked.end(),
                  [](const auto &a, const auto &b) { return a.first > b.first; });
        uint32_t take = std::min<uint32_t>(ELITES_PER_ISL, (uint32_t)ranked.size());
        for (uint32_t k = 0; k < take; ++k) {
            uint32_t t = ranked[k].second.first;
            uint32_t w = ranked[k].second.second;
            EliteCopy ec{};
            std::memcpy(ec.g, col.tiles[t].org[w].genome, sizeof(ec.g));
            checked_dce(ec.g, col.lib, col.audit);
            ec.island = isl;
            ec.credit = col.tiles[t].org[w].last_credit;
            elites.push_back(ec);
        }
    }
    if (elites.empty()) return;

    // Step 2: Build hash -> slot map for existing library entries & rewrite elites first
    std::unordered_map<uint64_t, uint32_t> hash_to_slot;
    for (uint32_t m = 0; m < LIB_MAX; ++m) {
        if (col.lib.entries[m].len > 0u) {
            hash_to_slot[entry_sem_hash(col.lib.entries[m])] = m;
        }
    }
    for (auto &ec : elites) {
        rewrite_genome_with_lib(ec.g, col.lib, hash_to_slot, col.audit);
    }

    // Fill empty slots only. Installed bytes and dependencies never change.
    for (uint32_t free_slot = lib_active_count(col.lib); free_slot < LIB_MAX; ++free_slot) {
        // Mine all valid 2..4 codon windows across elite corpus
        // Track non-overlapping occurrences per elite per semantic hash
        struct Agg {
            WindowExtract best_we;
            uint32_t occ = 0;
            uint32_t saved_codons = 0;
            uint32_t island_mask = 0;
        };
        std::unordered_map<uint64_t, Agg> cand_map;

        for (const auto &ec : elites) {
            // For each elite, record candidate spans per sem_hash, then count non-overlapping spans
            std::unordered_map<uint64_t, std::vector<std::pair<uint32_t, WindowExtract>>> per_elite;
            for (uint32_t wlen = 2u; wlen <= LIB_BODY_MAX; ++wlen) {
                for (uint32_t start = 0; start + wlen <= L_MAX; ++start) {
                    if (c_op(ec.g[start]) == 0u) break;
                    WindowExtract we = extract_window(ec.g, start, wlen, &col.lib, true);
                    if (!we.valid) continue;
                    if (hash_to_slot.count(we.sem_hash)) continue; // already in library
                    per_elite[we.sem_hash].push_back({start, we});
                }
            }
            for (auto &kv : per_elite) {
                uint64_t sh = kv.first;
                auto &vec = kv.second;
                std::sort(vec.begin(), vec.end(), [](const auto &a, const auto &b) {
                    if (a.first != b.first) return a.first < b.first;
                    return a.second.len < b.second.len;
                });
                uint32_t last_end = 0;
                uint32_t non_ov = 0;
                uint32_t saved = 0;
                const WindowExtract *rep = nullptr;
                for (const auto &item : vec) {
                    if (!same_body(item.second.body, item.second.len,
                                   vec.front().second.body, vec.front().second.len, col.lib))
                        throw std::runtime_error("unequal truth tables grouped by hash");
                    if (item.first >= last_end) {
                        ++non_ov;
                        saved += item.second.len - 1u;
                        last_end = item.first + item.second.len;
                        if (!rep || item.second.len < rep->len ||
                            (item.second.len == rep->len && item.second.unrolled_ops < rep->unrolled_ops)) {
                            rep = &item.second;
                        }
                    }
                }
                if (non_ov > 0 && rep != nullptr) {
                    auto &agg = cand_map[sh];
                    if (agg.occ && !same_body(agg.best_we.body, agg.best_we.len,
                                              rep->body, rep->len, col.lib))
                        throw std::runtime_error("unequal elite truth tables grouped by hash");
                    agg.saved_codons += saved;
                    if (agg.occ == 0 || rep->len < agg.best_we.len ||
                        (rep->len == agg.best_we.len && rep->unrolled_ops < agg.best_we.unrolled_ops)) {
                        agg.best_we = *rep;
                    }
                    agg.occ += non_ov;
                    agg.island_mask |= (1u << ec.island);
                }
            }
        }

        // Greedy nonoverlapping-span codon savings, less representative body cost.
        bool found = false;
        StitchCandidate best{};
        best.mdl_gain = 4; // require at least four net codons
        for (const auto &kv : cand_map) {
            const Agg &agg = kv.second;
            int32_t len = (int32_t)agg.best_we.len;
            int32_t gain = static_cast<int32_t>(agg.saved_codons) - len;
            if ((!found && gain >= best.mdl_gain) || gain > best.mdl_gain ||
                (gain == best.mdl_gain && found && agg.best_we.sem_hash < best.sem_hash)) {
                found = true;
                best.mdl_gain = gain;
                for (uint32_t k = 0; k < LIB_BODY_MAX; ++k) best.body[k] = agg.best_we.body[k];
                best.len = agg.best_we.len;
                best.depth = agg.best_we.depth;
                best.arity = agg.best_we.arity;
                best.unrolled_ops = agg.best_we.unrolled_ops;
                best.sem_hash = agg.best_we.sem_hash;
                best.occ_count = agg.occ;
                best.island_mask = agg.island_mask;
            }
        }
        if (!found) break;

        // Install winning Stitch abstraction into free_slot
        LibEntry &slot = col.lib.entries[free_slot];
        for (uint32_t k = 0; k < LIB_BODY_MAX; ++k) slot.body[k] = (k < best.len) ? best.body[k] : 0u;
        slot.len = best.len;
        slot.depth = best.depth;
        slot.arity = best.arity;
        slot.unrolled_ops = best.unrolled_ops;
        slot.use_count = best.occ_count;
        set_entry_sem_hash(slot, best.sem_hash);
        hash_to_slot[best.sem_hash] = (uint32_t)free_slot;

        // Rewrite elite corpus immediately so next greedy pick sees compressed genomes
        for (auto &ec : elites) {
            rewrite_genome_with_lib(ec.g, col.lib, hash_to_slot, col.audit);
        }
    }

    // Every compaction, mastery-gated DCE and individual substitution is
    // checked over all 4,096 inputs without task labels.
    for (auto &tile : col.tiles) {
        for (auto &org : tile.org) {
            if (org.last_exact >= 48u) checked_dce(org.genome, col.lib, col.audit);
            col.total_rewrites += rewrite_genome_with_lib(org.genome, col.lib, hash_to_slot, col.audit);
        }
    }
    check_conservation(col);
}

static void add_random_macro_batch(Colony &col, uint32_t seed, uint32_t gen, uint32_t add_count) {
    uint64_t rng = splitmix64(((uint64_t)seed << 16) ^ (uint64_t)gen ^ 0xA11CE5EEDULL);
    std::unordered_set<uint64_t> used_h;
    for (uint32_t m = 0; m < LIB_MAX; ++m) {
        if (col.lib.entries[m].len > 0u) used_h.insert(entry_sem_hash(col.lib.entries[m]));
    }
    uint32_t added = 0;
    for (uint32_t m = 0; m < LIB_MAX && added < add_count; ++m) {
        if (col.lib.entries[m].len > 0u) continue;
        LibEntry e{};
        for (int tries = 0; tries < 50; ++tries) {
            e = sample_random_valid_entry(rng);
            uint64_t h = entry_sem_hash(e);
            if (e.len && used_h.insert(h).second) break;
            e = {};
        }
        if (!used_h.count(entry_sem_hash(e)) || !e.len)
            throw std::runtime_error("failed to sample distinct active macro");
        col.lib.entries[m] = e;
        ++added;
    }
}

// ============================================================================
// 10. Core Ecological Generation Step (All 4 Arms Share Exact Conserved Ledger)
// ============================================================================
enum ArmId : uint32_t {
    ARM0_FLAT           = 0u,
    ARM1_RANDOM_MACRO   = 1u,
    ARM2_KIRBY          = 2u,
    ARM3_STITCH         = 3u,
    ARM4_DCE_RENT       = 4u,
    ARM5_TUTOR          = 5u,
    ARM6_MATCHED_RANDOM = 6u
};

static inline void score_bits4(const Bits4 &pred, const Bits4 &tgt, uint32_t &out_credit, uint16_t &out_exact) {
    uint64_t d0 = pred.b[0] ^ tgt.b[0];
    uint64_t d1 = pred.b[1] ^ tgt.b[1];
    uint64_t d2 = pred.b[2] ^ tgt.b[2];
    uint64_t d3 = pred.b[3] ^ tgt.b[3];
    uint64_t exact_mask = ~(d0 | d1 | d2 | d3);
    uint32_t exact_cnt = (uint32_t)__builtin_popcountll(exact_mask);
    uint32_t bit_diff  = (uint32_t)(__builtin_popcountll(d0) + __builtin_popcountll(d1) +
                                    __builtin_popcountll(d2) + __builtin_popcountll(d3));
    uint32_t raw_pts   = (256u - bit_diff) + (exact_cnt << 2); // [0..512], chance=144
    out_credit = (raw_pts > 160u) ? (raw_pts - 160u) : 0u;     // [0..352]
    out_exact  = (uint16_t)exact_cnt;
}

static inline void score_bits4_masked(const Bits4 &pred, const Bits4 &tgt, uint64_t mask16,
                                      uint32_t &out_pts, uint32_t &out_exact) {
    uint64_t d0 = (pred.b[0] ^ tgt.b[0]) & mask16;
    uint64_t d1 = (pred.b[1] ^ tgt.b[1]) & mask16;
    uint64_t d2 = (pred.b[2] ^ tgt.b[2]) & mask16;
    uint64_t d3 = (pred.b[3] ^ tgt.b[3]) & mask16;
    uint64_t exact_mask = (~(d0 | d1 | d2 | d3)) & mask16;
    out_exact = (uint32_t)__builtin_popcountll(exact_mask);
    uint32_t bit_diff = (uint32_t)(__builtin_popcountll(d0) + __builtin_popcountll(d1) +
                                   __builtin_popcountll(d2) + __builtin_popcountll(d3));
    out_pts = (64u - bit_diff) + (out_exact << 2);
}

// Kirby Bottleneck Generation (Arm 2): replaces normal eval on every K-th gen
// Uses 4 candidates x 16 bottleneck inputs = 64 input-evals per organism (EXACT 1.0x budget match!)
// Draws tutors from local GC-C2 spatial ring (+/- 8 tiles) to preserve multi-lineage diversity!
static void step_kirby_bottleneck(Colony &col, const std::array<TaskBatch, N_ISLANDS> &tasks,
                                  uint32_t seed, uint32_t gen, bool teacher) {
    struct TileBest { uint32_t g[L_MAX]; uint32_t sc; };
    std::array<TileBest, N_TILES> tile_best{};
    for (uint32_t t = 0; t < N_TILES; ++t) {
        uint32_t bw = 0, bsc = 0;
        for (uint32_t w = 0; w < W_PER_TILE; ++w) {
            const Organism &o = col.tiles[t].org[w];
            uint32_t sc = o.last_credit * 8u + (uint32_t)o.last_exact * 16u;
            if (w == 0 || sc > bsc) { bsc = sc; bw = w; }
        }
        std::memcpy(tile_best[t].g, col.tiles[t].org[bw].genome, sizeof(tile_best[t].g));
        tile_best[t].sc = bsc;
    }

    // 16-input bottleneck mask per island (4 candidates x 16 inputs = 64 input-evals/org!)
    for (uint32_t t = 0; t < N_TILES; ++t) {
        uint32_t isl = t / TILES_PER_ISL;
        uint32_t isl_base = isl * TILES_PER_ISL;
        uint32_t local_t = t - isl_base;
        const TaskBatch &tb = tasks[isl];
        uint32_t hmask = mix32(seed ^ (gen * 0x9e3779b1u) ^ (isl * 0x85ebca6bu));
        uint32_t shift = (hmask & 3u) * 16u;
        constexpr uint64_t mask16 = 0xFFFFULL;
        auto narrow = [shift](Bits4 input) {
            for (auto &plane : input.b) plane = (plane >> shift) & mask16;
            return input;
        };
        const Bits4 a = narrow(tb.train_A), b = narrow(tb.train_B), c = narrow(tb.train_C);
        const Bits4 truth = narrow(tb.train_Y);

        Tile &tile = col.tiles[t];
        uint32_t elite_w = 0;
        for (uint32_t w = 1; w < W_PER_TILE; ++w) {
            if (tile.org[w].last_credit > tile.org[elite_w].last_credit) elite_w = w;
        }

        // Find best tutor in local +/- 8 ring
        uint32_t best_tutor_t = t;
        uint32_t best_tutor_sc = tile_best[t].sc;
        for (int32_t d = -8; d <= 8; ++d) {
            uint32_t nt = isl_base + ring_neighbor_152(local_t, d);
            if (tile_best[nt].sc > best_tutor_sc) {
                best_tutor_sc = tile_best[nt].sc;
                best_tutor_t = nt;
            }
        }

        for (uint32_t w = 0; w < W_PER_TILE; ++w) {
            Organism &o = tile.org[w];
            transfer_exact(o.energy, tile.chemo, BASAL_COST);
            uint32_t rng = mix32(seed ^ (gen * 0xc2b2ae35u) ^ (t * 0x27d4eb2du) ^ (w * 0x165667b1u));
            const uint32_t *base_g = (w == elite_w) ? o.genome : tile_best[best_tutor_t].g;

            uint32_t best_g[L_MAX];
            std::memcpy(best_g, base_g, sizeof(best_g));
            int32_t best_score = -1000000;
            uint32_t best_pts = 0, best_ex = 0;

            Bits4 tutor{};
            // Evaluate 4 compact candidates on 16 bottleneck inputs (= 64 input-evals exact!)
            for (uint32_t cidx = 0; cidx < 4u; ++cidx) {
                uint32_t cand[L_MAX];
                std::memcpy(cand, base_g, sizeof(cand));
                if (cidx == 1u) {
                    // Try pruning 1 active codon to NOP (Kirby MDL parsimony!)
                    uint32_t ac = active_codons(cand);
                    if (ac > 1u) {
                        uint32_t pos = bounded_index(mix32(rng ^ 0x1111u), ac);
                        uint32_t seen = 0;
                        for (uint32_t i = 0; i < L_MAX; ++i) {
                            if (c_op(cand[i]) != 0u) {
                                if (seen == pos) { cand[i] = NOP_CODON; break; }
                                ++seen;
                            }
                        }
                        compact_genome(cand, col.lib, col.audit);
                    }
                } else if (cidx >= 2u) {
                    mutate_genome_arm(cand, base_g, rng ^ (cidx * 0x517cc1b7u), false, 0u, col.lib, col.audit);
                }
                Bits4 pred = eval_genome_bits4(cand, nullptr, a, b, c);
                if (cidx == 0) tutor = pred;
                uint32_t pts = 0, ex = 0;
                score_bits4_masked(pred, teacher ? tutor : truth, mask16, pts, ex);
                // Kirby score: bottleneck fidelity - parsimony penalty on active length
                int32_t sc = (int32_t)pts * 4 - (int32_t)active_codons(cand) * 3;
                if (sc > best_score) {
                    best_score = sc;
                    best_pts = pts;
                    best_ex = ex;
                    std::memcpy(best_g, cand, sizeof(best_g));
                }
            }
            std::memcpy(o.genome, best_g, sizeof(o.genome));
            uint32_t est_raw = best_pts * 4u;
            o.last_credit = (est_raw > 160u) ? (est_raw - 160u) : 0u;
            o.last_exact  = (uint16_t)(best_ex * 4u);
            uint32_t reward = o.last_credit >> 2;
            uint32_t room = (o.energy < MAX_ORG_E) ? (MAX_ORG_E - o.energy) : 0u;
            transfer_exact(tile.chemo, o.energy, std::min(reward, room));
            o.age++;
        }
    }
    const uint64_t predictions = uint64_t(N_ORG) * 64;
    col.total_input_evals += predictions;
    col.fitness_invocations += uint64_t(N_ORG) * 4;
    if (teacher) col.teacher_label_comparisons += predictions;
    check_conservation(col);
}

static void step_generation(Colony &col, const std::array<TaskBatch, N_ISLANDS> &tasks,
                            ArmId arm, uint32_t seed, uint32_t gen, bool allow_lib) {
    const ColonyLibrary *lib_ptr = allow_lib ? &col.lib : nullptr;
    const uint32_t active_lib_n = allow_lib ? lib_active_count(col.lib) : 0u;
    const bool matched_treatment = arm == ARM3_STITCH || arm == ARM4_DCE_RENT || arm == ARM6_MATCHED_RANDOM;
    const uint32_t code_rent = matched_treatment ? CODE_RENT_STITCH : 0u;

    // Step 1: Evaluate all 14,592 organisms & update conserved tile-local ATP
    for (uint32_t t = 0; t < N_TILES; ++t) {
        uint32_t isl = t / TILES_PER_ISL;
        const TaskBatch &tb = tasks[isl];
        Tile &tile = col.tiles[t];
        for (uint32_t w = 0; w < W_PER_TILE; ++w) {
            Organism &o = tile.org[w];
            uint32_t ac = active_codons(o.genome);
            uint32_t cost = BASAL_COST + code_rent * ac;
            transfer_exact(o.energy, tile.chemo, cost);

            Bits4 pred = eval_genome_bits4(o.genome, lib_ptr, tb.train_A, tb.train_B, tb.train_C);
            uint32_t credit = 0;
            uint16_t exact = 0;
            score_bits4(pred, tb.train_Y, credit, exact);
            o.last_credit = credit;
            o.last_exact  = exact;

            // Conserved ATP payout from tile chemostat (capped at MAX_ORG_E)
            uint32_t reward = (credit >> 2); // up to 88 ATP/gen
            uint32_t room = (o.energy < MAX_ORG_E) ? (MAX_ORG_E - o.energy) : 0u;
            transfer_exact(tile.chemo, o.energy, std::min(reward, room));
            o.age++;
        }
    }
    col.total_input_evals += uint64_t(N_ORG) * BATCH_N;
    col.fitness_invocations += N_ORG;

    // Step 2: Snapshot tile elites for thread-safe read-only parent selection (zero race!)
    struct TileElite {
        uint32_t g[L_MAX];
        uint32_t fitness;
    };
    auto calc_fit = [code_rent](const Organism &o) -> uint32_t {
        uint32_t ac = active_codons(o.genome);
        uint32_t f = o.last_credit * 16u + (uint32_t)o.last_exact * 32u + (o.energy >> 2);
        // Mastery-gated MDL parsimony tie-breaker in Arm 3 (zero penalty during early search!)
        if (code_rent > 0u && o.last_exact >= 56u) {
            uint32_t pen = ac * 8u;
            f = (f > pen) ? (f - pen) : 0u;
        }
        return f;
    };
    std::array<TileElite, N_TILES> tile_elites;
    for (uint32_t t = 0; t < N_TILES; ++t) {
        const Tile &tile = col.tiles[t];
        uint32_t best_w = 0;
        uint32_t best_f = calc_fit(tile.org[0]);
        for (uint32_t w = 1; w < W_PER_TILE; ++w) {
            uint32_t f = calc_fit(tile.org[w]);
            if (f > best_f) { best_f = f; best_w = w; }
        }
        std::memcpy(tile_elites[t].g, tile.org[best_w].genome, sizeof(tile_elites[t].g));
        tile_elites[t].fitness = best_f;
    }

    // Step 3: Conserved death, hazard, active non-elite turnover & 4-way island tournament (identical across all 4 arms!)
    for (uint32_t t = 0; t < N_TILES; ++t) {
        uint32_t isl = t / TILES_PER_ISL;
        uint32_t isl_base = isl * TILES_PER_ISL;
        Tile &tile = col.tiles[t];

        // Identify tile elite (shielded: 0 mutations, 1/64 rare hazard)
        uint32_t elite_w = 0;
        uint32_t elite_f = calc_fit(tile.org[0]);
        for (uint32_t w = 1; w < W_PER_TILE; ++w) {
            uint32_t f = calc_fit(tile.org[w]);
            if (f > elite_f) { elite_f = f; elite_w = w; }
        }

        // Turn over starved, hazard-hit, or 50% of non-elite workers every gen (prevents clone-lock!)
        for (uint32_t w = 0; w < W_PER_TILE; ++w) {
            Organism &o = tile.org[w];
            uint32_t rng = mix32(seed ^ (gen * 0x9e3779b1u) ^ (t * 0x85ebca6bu) ^ (w * 0xc2b2ae35u) ^ 0x7f4a7c15u);
            bool is_elite = (w == elite_w);
            bool haz = is_elite ? ((rng & 63u) == 0u) : ((rng & 15u) == 0u);
            bool starved = (o.energy < MIN_ALIVE_E);
            bool turnover = (!is_elite && ((rng & 1u) == 0u));

            if (starved || haz || turnover) {
                // Liquidate old organism's ATP strictly back into local tile chemostat (0 drift!)
                transfer_exact(o.energy, tile.chemo, o.energy);

                // Pick parent via GC-C2 1D spatial ring tournament (radius +/- 4 tiles, preserves multi-lineage diversity!)
                uint32_t local_t = t - isl_base;
                uint32_t p_tile = t;
                uint32_t p_fit = 0;
                uint32_t p2_tile = t;
                uint32_t p2_fit = 0;
                if ((rng & 127u) == 0u) {
                    uint32_t other_isl = (isl + 1u + ((rng >> 8) & 15u)) & 15u;
                    p_tile = other_isl * TILES_PER_ISL + bounded_index(mix32(rng ^ 0xbcace719u), TILES_PER_ISL);
                    p2_tile = p_tile;
                } else {
                    for (uint32_t k = 0; k < 4u; ++k) {
                        rng = mix32(rng ^ (0x27d4eb2du + k));
                        // Symmetric offset in {-4,-3,-2,-1,+1,+2,+3,+4} (branch-only, 0 div)
                        int32_t dist = (int32_t)(rng & 3u) + 1;
                        int32_t off = ((rng >> 2) & 1u) ? dist : -dist;
                        if (k == 0) off = 0; // include self tile in tournament!
                        uint32_t cand_t = isl_base + ring_neighbor_152(local_t, off);
                        uint32_t cf = tile_elites[cand_t].fitness;
                        if (k == 0 || cf > p_fit) {
                            p2_fit = p_fit; p2_tile = p_tile;
                            p_fit = cf; p_tile = cand_t;
                        } else if (k == 1 || cf > p2_fit) {
                            p2_fit = cf; p2_tile = cand_t;
                        }
                    }
                }
                // 12.5% 2-point crossover between top 2 tournament parents, then mutate (identical across all 4 arms!)
                uint32_t base_g[L_MAX];
                if (((rng >> 20) & 7u) == 0u && p2_tile != p_tile) {
                    crossover_genomes(base_g, tile_elites[p_tile].g, tile_elites[p2_tile].g, rng ^ 0x33333333u);
                } else {
                    std::memcpy(base_g, tile_elites[p_tile].g, sizeof(base_g));
                }
                if (tile_elites[p_tile].fitness > elite_f && ((rng >> 24) & 7u) == 0u) {
                    std::memcpy(o.genome, base_g, sizeof(o.genome));
                } else {
                    mutate_genome_arm(o.genome, base_g, rng ^ 0xabcdef01u, allow_lib, active_lib_n, col.lib, col.audit);
                }
                // Endow child strictly from local tile chemostat (0 per-tile drift!)
                transfer_exact(tile.chemo, o.energy, E_CHILD);
                o.age = 0u;
                o.last_credit = 0u;
                o.last_exact = 0u;
            }
        }
    }
    check_conservation(col);
}

// ============================================================================
// 11. Sealed-Input Evaluation & Causal Knockout L_eff Measurement
// ============================================================================
struct IslandEvalMetrics {
    double   best_sealed_acc = 0.0; // exact 4-bit match on 64 sealed test inputs
    double   top16_sealed_acc = 0.0;
    uint32_t best_L_germ = 0;
    uint32_t best_L_germ_causal = 0;
    uint32_t best_L_eff_unrolled = 0;
    uint32_t best_L_eff_causal = 0;
    uint32_t best_lib_calls = 0;
    uint32_t exhaustive_matches = 0;
    uint64_t diagnostic_predictions = 0;
    uint64_t exhaustive_label_comparisons = 0;
    std::array<uint32_t, L_MAX> genome{};
};

// Flatten genome into a primitive op sequence (with register renaming into local scratch) for exact primitive knockout!
struct FlatOp {
    uint32_t op, dst, s1, s2, imm;
};

static Bits4 eval_genome_with_prim_knockout(const uint32_t g[L_MAX], const ColonyLibrary *lib,
                                               const Bits4 &A, const Bits4 &B, const Bits4 &C,
                                               int ko_prim_idx, int &total_prims_out) {
    Bits4 r[4] = { A, B, C, {0,0,0,0} };
    int pidx = 0;
    auto run_lib = [&](auto &&self, uint32_t m, const Bits4 &a0, const Bits4 &a1, int cd) -> Bits4 {
        const LibEntry &e = lib->entries[m];
        if (e.len == 0u || cd > 2) return a0;
        Bits4 f[4] = { a0, a1, {0,0,0,0}, {0,0,0,0} };
        for (uint32_t i = 0; i < e.len; ++i) {
            uint32_t c = e.body[i];
            uint32_t op = c_op(c);
            uint32_t dst = c_dst(c), s1 = c_s1(c), s2 = c_s2(c);
            if (op == 0u) continue;
            if (op < N_PRIM_OPS) {
                int cur = pidx++;
                if (cur != ko_prim_idx) {
                    f[dst] = exec_prim_bits4(op, f[s1], f[s2], c_imm(c), f[dst]);
                }
            } else {
                uint32_t cm = op - N_PRIM_OPS;
                if (cm < LIB_MAX && lib->entries[cm].len > 0 && cd < 2) {
                    f[dst] = self(self, cm, f[s1], f[s2], cd + 1);
                }
            }
        }
        return f[0];
    };
    for (uint32_t i = 0; i < L_MAX; ++i) {
        uint32_t c = g[i];
        uint32_t op = c_op(c);
        if (op == 0u) continue;
        uint32_t dst = c_dst(c), s1 = c_s1(c), s2 = c_s2(c);
        if (op < N_PRIM_OPS) {
            int cur = pidx++;
            if (cur != ko_prim_idx) {
                r[dst] = exec_prim_bits4(op, r[s1], r[s2], c_imm(c), r[dst]);
            }
        } else if (lib != nullptr) {
            uint32_t m = op - N_PRIM_OPS;
            if (m < LIB_MAX && lib->entries[m].len > 0u) {
                r[dst] = run_lib(run_lib, m, r[s1], r[s2], 1);
            }
        }
    }
    total_prims_out = pidx;
    return r[0];
}

static std::array<IslandEvalMetrics, N_ISLANDS> evaluate_colony_sealed(
    const Colony &col, const std::array<TaskBatch, N_ISLANDS> &tasks, bool allow_lib, bool final, bool heldout, bool shuffled) {
    const ColonyLibrary *lib_ptr = allow_lib ? &col.lib : nullptr;
    std::array<IslandEvalMetrics, N_ISLANDS> out{};
    for (uint32_t isl = 0; isl < N_ISLANDS; ++isl) {
        const TaskBatch &tb = tasks[isl];
        // Pick top 16 by TRAINING credit (zero peeking at sealed test inputs during selection!)
        std::vector<std::pair<uint32_t, std::pair<uint32_t, uint32_t>>> ranked;
        ranked.reserve(ORG_PER_ISL);
        uint32_t t0 = isl * TILES_PER_ISL;
        for (uint32_t dt = 0; dt < TILES_PER_ISL; ++dt) {
            uint32_t t = t0 + dt;
            for (uint32_t w = 0; w < W_PER_TILE; ++w) {
                const Organism &o = col.tiles[t].org[w];
                uint32_t sc = o.last_credit * 8u + (uint32_t)o.last_exact * 16u;
                ranked.push_back({sc, {t, w}});
            }
        }
        std::partial_sort(ranked.begin(), ranked.begin() + 16, ranked.end(),
                          [](const auto &a, const auto &b) { return a.first > b.first; });

        double sum16 = 0.0;
        for (uint32_t k = 0; k < 16; ++k) {
            const Organism &o = col.tiles[ranked[k].second.first].org[ranked[k].second.second];
            Bits4 pred = eval_genome_bits4(o.genome, lib_ptr, tb.test_A, tb.test_B, tb.test_C);
            out[isl].diagnostic_predictions += 64;
            uint32_t cr = 0; uint16_t ex = 0;
            score_bits4(pred, tb.test_Y, cr, ex);
            double acc = (double)ex / 64.0;
            sum16 += acc;
            if (k == 0) {
                out[isl].best_sealed_acc = acc;
                out[isl].best_L_germ = active_codons(o.genome);
                uint32_t lcalls = 0;
                for (uint32_t i = 0; i < L_MAX; ++i) if (c_op(o.genome[i]) >= N_PRIM_OPS) ++lcalls;
                out[isl].best_lib_calls = lcalls;

                if (final) {
                    std::copy_n(o.genome, L_MAX, out[isl].genome.begin());
                    if (!shuffled) {
                        for (unsigned idx = 0; idx < 4096; ++idx) {
                            const auto a = idx & 15u, b = (idx >> 4) & 15u, c = idx >> 8;
                            const auto expected = heldout ? eval_heldout_task_scalar(isl, a, b, c)
                                                          : eval_train_task_scalar(isl, a, b, c);
                            out[isl].exhaustive_matches += eval_genome_scalar(o.genome, lib_ptr, a, b, c) == expected;
                        }
                        out[isl].diagnostic_predictions += 4096;
                        out[isl].exhaustive_label_comparisons = 4096;
                    }
                    int total_prims = 0;
                    Bits4 base_sig = eval_genome_with_prim_knockout(
                        o.genome, lib_ptr, tb.test_A, tb.test_B, tb.test_C, -1, total_prims);
                    out[isl].diagnostic_predictions += 64;
                    if (!same_bits(base_sig, pred)) throw std::runtime_error("knockout interpreter mismatch");
                    out[isl].best_L_eff_unrolled = (uint32_t)total_prims;

                    // Primitive causal knockout
                    uint32_t prim_causal = 0;
                    for (int p = 0; p < total_prims; ++p) {
                        int dummy = 0;
                        Bits4 sig = eval_genome_with_prim_knockout(
                            o.genome, lib_ptr, tb.test_A, tb.test_B, tb.test_C, p, dummy);
                        out[isl].diagnostic_predictions += 64;
                        if (!same_bits(sig, base_sig)) ++prim_causal;
                    }
                    out[isl].best_L_eff_causal = prim_causal;

                    // Germline codon causal knockout
                    uint32_t germ_causal = 0;
                    for (uint32_t i = 0; i < L_MAX; ++i) {
                        if (c_op(o.genome[i]) == 0u) continue;
                        uint32_t mod_g[L_MAX];
                        std::memcpy(mod_g, o.genome, sizeof(mod_g));
                        mod_g[i] = NOP_CODON;
                        int dummy = 0;
                        Bits4 sig = eval_genome_with_prim_knockout(
                            mod_g, lib_ptr, tb.test_A, tb.test_B, tb.test_C, -1, dummy);
                        out[isl].diagnostic_predictions += 64;
                        if (!same_bits(sig, base_sig)) ++germ_causal;
                    }
                    out[isl].best_L_germ_causal = germ_causal;
                }
            }
        }
        out[isl].top16_sealed_acc = sum16 / 16.0;
    }
    return out;
}

// Zero-shot selects the source winner by its Phase-1 credit, and only then
// measures held-out sealed accuracy. No adaptation labels select the winner.
static double evaluate_warm_zeroshot(const Colony &col,
    const std::array<TaskBatch, N_ISLANDS> &held_tasks, bool allow_lib) {
    double sum = 0;
    for (uint32_t isl = 0; isl < N_ISLANDS; ++isl) {
        const uint32_t start = isl * TILES_PER_ISL;
        const Organism *best = &col.tiles[start].org[0];
        auto rank = [](const Organism &o) { return 8u * o.last_credit + 16u * o.last_exact; };
        for (uint32_t tile = start; tile < start + TILES_PER_ISL; ++tile)
            for (const auto &org : col.tiles[tile].org)
                if (rank(org) > rank(*best)) best = &org;
        const auto &tb = held_tasks[isl];
        const auto pred = eval_genome_bits4(best->genome, allow_lib ? &col.lib : nullptr,
                                           tb.test_A, tb.test_B, tb.test_C);
        uint32_t credit = 0;
        uint16_t exact = 0;
        score_bits4(pred, tb.test_Y, credit, exact);
        sum += double(exact) / 64;
    }
    return sum / N_ISLANDS;
}

struct DisjointReport {
    double max_train_heldout_overlap = 0.0;
    double mean_train_heldout_overlap = 0.0;
    double max_heldout_heldout_overlap = 0.0;
    double max_train_train_overlap = 0.0;
};
static DisjointReport verify_task_disjointness();

// ============================================================================
// 12. Full Run Structure & Startup Verification Self-Tests
// ============================================================================
struct RunResult {
    std::string arm_name;
    uint32_t arm_id;
    uint32_t seed;
    bool label_shuffle;

    // Phase 1 (Train T0..T15)
    double train_mean_sealed_acc = 0.0;
    double train_tier1_acc = 0.0;
    double train_tier2_acc = 0.0;
    double train_tier3_acc = 0.0;
    uint32_t train_solved_80 = 0;
    uint32_t train_solved_100 = 0;
    double train_mean_L_germ_causal = 0.0;
    double train_mean_L_eff_causal = 0.0;
    double train_compression_ratio = 1.0;
    uint32_t lib_active_slots = 0;
    uint32_t lib_gt_blocks_discovered = 0;
    uint32_t lib_depth2_slots = 0;
    std::string frozen_lib_hash;
    uint64_t rom_frozen_epoch_ns = 0;
    uint64_t heldout_first_epoch_ns = 0;
    DisjointReport disjointness{};
    RewriteAudit rewrite;
    uint64_t startup_body_truth_tables = 0;
    uint64_t sleep_body_truth_tables = 0;
    uint64_t discovery_body_truth_tables = 0;
    uint64_t lifecycle_body_truth_tables = 0;
    std::array<uint64_t, 3> phase_rewrite_checks{};
    std::array<uint64_t, 3> phase_compact_calls{};
    std::array<uint64_t, 3> phase_compact_changes{};
    std::array<uint32_t, 11> occupancy{};
    std::array<std::array<IslandEvalMetrics, N_ISLANDS>, 3> winners{};
    std::array<uint64_t, 3> fitness_invocations{};
    std::array<uint64_t, 3> teacher_label_comparisons{};
    std::array<uint64_t, 3> diagnostic_predictions{};
    std::array<uint64_t, 3> diagnostic_label_comparisons{};
    uint64_t total_rewrites = 0;
    uint64_t verify_rewrite_diffs = 0;
    std::array<double, N_ISLANDS> train_per_task_acc{};

    // Phase 2A (Cold-Start Pure Library Transfer on H0..H15)
    double cold_mean_sealed_acc = 0.0;
    double cold_tier2_acc = 0.0; // H0..H7 (2-block)
    double cold_tier3_acc = 0.0; // H8..H15 (3-block diamonds)
    uint32_t cold_solved_80 = 0;
    uint32_t cold_solved_100 = 0;
    double cold_mean_gens_to_80 = double(G_ADAPT + 1u);
    double cold_median_gens_to_80 = double(G_ADAPT + 1u);
    double cold_mean_L_germ_causal = 0.0;
    double cold_mean_L_eff_causal = 0.0;
    double cold_compression_ratio = 1.0;
    double cold_solved_compression_ratio = 1.0;
    std::array<double, N_ISLANDS> cold_per_task_acc{};
    std::array<uint32_t, N_ISLANDS> cold_gens_to_80{};

    // Phase 2B (Warm-Start Colony Transfer on H0..H15)
    double warm_zeroshot_acc = 0.0;
    double warm_mean_sealed_acc = 0.0;
    double warm_tier2_acc = 0.0;
    double warm_tier3_acc = 0.0;
    uint32_t warm_solved_80 = 0;
    uint32_t warm_solved_100 = 0;
    double warm_mean_gens_to_80 = double(G_ADAPT + 1u);
    double warm_median_gens_to_80 = double(G_ADAPT + 1u);
    std::array<double, N_ISLANDS> warm_per_task_acc{};
    std::array<uint32_t, N_ISLANDS> warm_gens_to_80{};

    // Integrity & Accounting
    uint64_t phase1_input_evals = 0;
    uint64_t phase2a_input_evals = 0;
    uint64_t phase2b_input_evals = 0;
    uint64_t max_tile_drift = 0;
    uint64_t max_global_drift = 0;
    double wall_seconds = 0.0;
};

static double median_of_u32(std::array<uint32_t, N_ISLANDS> v) {
    std::sort(v.begin(), v.end());
    return 0.5 * ((double)v[7] + (double)v[8]);
}

static RunResult run_single_arm_seed(ArmId arm, uint32_t seed, bool label_shuffle,
                                       const std::string &rom_path,
                                       const std::array<uint32_t, 11> &matched_occupancy) {
    auto t_start = std::chrono::steady_clock::now();
    RunResult res;
    static const char *NAMES[] = {"arm0_flat", "arm1_random_macro", "arm2_task_label_bottleneck",
        "arm3_thronglet_stitch", "arm4_flat_dce_rent", "arm5_teacher_transmission", "arm6_random_occupancy_dce_rent"};
    res.arm_name = label_shuffle ? (std::string(NAMES[arm]) + "_label_shuffle") : NAMES[arm];
    res.arm_id = (uint32_t)arm;
    res.seed = seed;
    res.label_shuffle = label_shuffle;

    const bool allow_lib = arm == ARM1_RANDOM_MACRO || arm == ARM3_STITCH || arm == ARM6_MATCHED_RANDOM;
    const bool bottleneck = arm == ARM2_KIRBY || arm == ARM5_TUTOR;
    const bool tutor = arm == ARM5_TUTOR;

    // Build ONLY Phase-1 Train Tasks (H0..H15 are NOT even constructed until Phase 1 finishes & library is frozen!)
    std::array<TaskBatch, N_ISLANDS> train_tasks;
    for (uint32_t i = 0; i < N_ISLANDS; ++i) {
        train_tasks[i] = build_task_batch(seed, i, false, label_shuffle);
    }

    Colony col;
    const auto body_calls_at_start = semantic_body_calls;
    init_colony_random(col, seed, allow_lib);

    // Phase 1: train on T0–T15.
    for (uint32_t g = 1; g <= G_TRAIN; ++g) {
        if (bottleneck && (g % SLEEP_PERIOD == 0u) && g < G_TRAIN) {
            step_kirby_bottleneck(col, train_tasks, seed, g, tutor);
        } else {
            step_generation(col, train_tasks, arm, seed, g, allow_lib);
            if (g % SLEEP_PERIOD == 0u && g < G_TRAIN) {
                if (arm == ARM3_STITCH) {
                    run_stitch_sleep(col, seed, g);
                } else if (arm == ARM1_RANDOM_MACRO) {
                    // Populate random macros on the exact same Sleep schedule (6 at g=50, 5 at g=100, 5 at g=150 -> 16 total)
                    uint32_t batch = (g == SLEEP_PERIOD) ? 6u : 5u;
                    add_random_macro_batch(col, seed, g, batch);
                } else if (arm == ARM4_DCE_RENT || arm == ARM6_MATCHED_RANDOM) {
                    if (arm == ARM6_MATCHED_RANDOM) {
                        const auto want = matched_occupancy[g / SLEEP_PERIOD - 1];
                        const auto old = lib_active_count(col.lib);
                        if (want < old || want > LIB_MAX) throw std::runtime_error("invalid paired occupancy");
                        add_random_macro_batch(col, seed, g, want - old);
                        if (lib_active_count(col.lib) != want) throw std::runtime_error("matched occupancy failed");
                    }
                    for (auto &tile : col.tiles)
                        for (auto &org : tile.org)
                            if (org.last_exact >= 48u) checked_dce(org.genome, col.lib, col.audit);
                    check_conservation(col);
                }
                res.occupancy[g / SLEEP_PERIOD - 1] = lib_active_count(col.lib);
            }
        }
    }

    // Persist and SHA-256 the literal ROM before instantiating any held-out labels.
    const ColonyLibrary frozen_lib = col.lib;
    res.frozen_lib_hash = retain_rom(frozen_lib, rom_path);
    res.rom_frozen_epoch_ns = epoch_ns();
    res.phase1_input_evals = col.total_input_evals;
    res.total_rewrites = col.total_rewrites;
    const auto after_phase_1 = semantic_body_calls;
    res.startup_body_truth_tables = body_calls_at_start;
    res.sleep_body_truth_tables = after_phase_1 - body_calls_at_start;
    res.fitness_invocations[0] = col.fitness_invocations;
    res.teacher_label_comparisons[0] = col.teacher_label_comparisons;
    res.lib_active_slots = lib_active_count(frozen_lib);
    {
        const auto ground_truth_hashes = compute_ground_truth_block_hashes();
        std::unordered_set<uint32_t> found_gt;
        uint32_t d2 = 0;
        for (uint32_t m = 0; m < LIB_MAX; ++m) {
            if (frozen_lib.entries[m].len > 0u) {
                if (frozen_lib.entries[m].depth >= 2u) ++d2;
                uint64_t sh = entry_sem_hash(frozen_lib.entries[m]);
                for (int bid = 0; bid < 6; ++bid) {
                    if (sh == ground_truth_hashes[bid]) {
                        const auto &entry = frozen_lib.entries[m];
                        const auto table = body_truth_table(entry.body, entry.len, &frozen_lib, false);
                        bool normal = true, swapped = true;
                        for (unsigned x = 0; x < 256; ++x) {
                            unsigned val = 0;
                            for (unsigned bit = 0; bit < 4; ++bit)
                                val |= ((table[x / 64].b[bit] >> (x & 63)) & 1ULL) << bit;
                            const auto a = x & 15, b = x >> 4;
                            const auto labels = [bid](unsigned first, unsigned second) {
                                switch (bid) {
                                    case 0: return B0(first, second);
                                    case 1: return B1(first, second);
                                    case 2: return B2(first, second);
                                    case 3: return B3(first, second);
                                    case 4: return B4(first, second);
                                    default: return B5(first, second);
                                }
                            };
                            normal &= val == labels(a, b);
                            swapped &= val == labels(b, a);
                        }
                        if (normal || swapped) found_gt.insert(bid);
                    }
                }
            }
        }
        res.lib_gt_blocks_discovered = (uint32_t)found_gt.size();
        res.lib_depth2_slots = d2;
    }

    res.discovery_body_truth_tables = semantic_body_calls - after_phase_1;
    // Evaluate Phase 1 on sealed test inputs of T0..T15
    auto tr_eval = evaluate_colony_sealed(col, train_tasks, allow_lib, true, false, label_shuffle);
    double sum_tr = 0, sum_t1 = 0, sum_t2 = 0, sum_t3 = 0;
    double sum_lg = 0, sum_le = 0;
    for (uint32_t i = 0; i < N_ISLANDS; ++i) {
        double a = tr_eval[i].best_sealed_acc;
        res.train_per_task_acc[i] = a;
        sum_tr += a;
        if (i < 6) sum_t1 += a;
        else if (i < 12) sum_t2 += a;
        else sum_t3 += a;
        if (a >= 0.80) res.train_solved_80++;
        if (a >= 0.9999) res.train_solved_100++;
        sum_lg += tr_eval[i].best_L_germ_causal;
        sum_le += tr_eval[i].best_L_eff_causal;
    }
    res.train_mean_sealed_acc = sum_tr / 16.0;
    res.train_tier1_acc = sum_t1 / 6.0;
    res.train_tier2_acc = sum_t2 / 6.0;
    res.train_tier3_acc = sum_t3 / 4.0;
    res.train_mean_L_germ_causal = sum_lg / 16.0;
    res.train_mean_L_eff_causal = sum_le / 16.0;
    res.train_compression_ratio = (sum_lg > 0.0) ? (sum_le / sum_lg) : -1.0;

    // ---- ZERO-LEAK CAUSAL FIREWALL: Only NOW instantiate H0..H15! ----
    res.heldout_first_epoch_ns = epoch_ns();
    if (res.heldout_first_epoch_ns <= res.rom_frozen_epoch_ns)
        throw std::runtime_error("ROM freeze must precede held-out evaluation");
    if (!label_shuffle) res.disjointness = verify_task_disjointness();
    std::array<TaskBatch, N_ISLANDS> held_tasks;
    for (uint32_t i = 0; i < N_ISLANDS; ++i) {
        held_tasks[i] = build_task_batch(seed, i, true, label_shuffle);
    }

    // ---- PHASE 2A: Cold-Start Pure Library Transfer on H0..H15 (Frozen Library ONLY!) ----
    Colony col_cold;
    col_cold.lib = frozen_lib; // Frozen 512 B SRAM ROM!
    init_colony_random(col_cold, seed ^ 0x55AA55AAu, allow_lib);
    res.cold_gens_to_80.fill(G_ADAPT + 1u);

    for (uint32_t g = 1; g <= G_ADAPT; ++g) {
        if (bottleneck && (g % SLEEP_PERIOD == 0u) && g < G_ADAPT) {
            step_kirby_bottleneck(col_cold, held_tasks, seed ^ 0x55AA55AAu, g, tutor);
        } else {
            step_generation(col_cold, held_tasks, arm, seed ^ 0x55AA55AAu, g, allow_lib);
            // Notice: Arm 3 library stays 100% FROZEN during Phase 2A! Zero Sleep updates!
        }
        // Check few-shot adaptation speed every 5 gens (and gen 1, 2, 3, 4, 5, 10, ..., 200)
        if (g <= 20u || (g % 5u == 0u) || g == G_ADAPT) {
            auto cur = evaluate_colony_sealed(col_cold, held_tasks, allow_lib, false, true, label_shuffle);
            res.diagnostic_predictions[1] += uint64_t(N_ISLANDS) * 16 * 64;
            res.diagnostic_label_comparisons[1] += uint64_t(N_ISLANDS) * 16 * 64;
            for (uint32_t i = 0; i < N_ISLANDS; ++i) {
                if (res.cold_gens_to_80[i] > G_ADAPT && cur[i].best_sealed_acc >= 0.80) {
                    res.cold_gens_to_80[i] = g;
                }
            }
        }
    }
    res.phase2a_input_evals = col_cold.total_input_evals;

    auto cold_eval = evaluate_colony_sealed(col_cold, held_tasks, allow_lib, true, true, label_shuffle);
    double sum_c = 0, sum_c2 = 0, sum_c3 = 0, sum_cg = 0, sum_clg = 0, sum_cle = 0;
    double sum_sol_lg = 0, sum_sol_le = 0;
    for (uint32_t i = 0; i < N_ISLANDS; ++i) {
        double a = cold_eval[i].best_sealed_acc;
        res.cold_per_task_acc[i] = a;
        sum_c += a;
        if (i < 8) sum_c2 += a; else sum_c3 += a;
        if (a >= 0.80) {
            res.cold_solved_80++;
            sum_sol_lg += cold_eval[i].best_L_germ_causal;
            sum_sol_le += cold_eval[i].best_L_eff_causal;
        }
        if (a >= 0.9999) res.cold_solved_100++;
        sum_cg += res.cold_gens_to_80[i];
        sum_clg += cold_eval[i].best_L_germ_causal;
        sum_cle += cold_eval[i].best_L_eff_causal;
    }
    res.cold_mean_sealed_acc = sum_c / 16.0;
    res.cold_tier2_acc = sum_c2 / 8.0;
    res.cold_tier3_acc = sum_c3 / 8.0;
    res.cold_mean_gens_to_80 = sum_cg / 16.0;
    res.cold_median_gens_to_80 = median_of_u32(res.cold_gens_to_80);
    res.cold_mean_L_germ_causal = sum_clg / 16.0;
    res.cold_mean_L_eff_causal = sum_cle / 16.0;
    res.cold_compression_ratio = (sum_clg > 0.0) ? (sum_cle / sum_clg) : -1.0;
    res.cold_solved_compression_ratio = (sum_sol_lg > 0.0) ? (sum_sol_le / sum_sol_lg) : -1.0;

    // ---- PHASE 2B: Warm-Start Colony Transfer on H0..H15 (Phase-1 Colony + Frozen Library!) ----
    Colony col_warm = col; // Exact copy of Phase-1 final colony + frozen library
    col_warm.total_input_evals = 0;
    col_warm.audit = {};
    col_warm.fitness_invocations = 0;
    col_warm.teacher_label_comparisons = 0;
    res.warm_zeroshot_acc = evaluate_warm_zeroshot(col_warm, held_tasks, allow_lib);
    res.diagnostic_predictions[2] += N_ISLANDS * 64;
    res.diagnostic_label_comparisons[2] += N_ISLANDS * 64;
    // Reset energies cleanly to standard TILE_E0 conservation so warm-start begins with identical ATP pool
    for (uint32_t t = 0; t < N_TILES; ++t) {
        col_warm.tiles[t].chemo = INIT_CHEMO_E;
        for (uint32_t w = 0; w < W_PER_TILE; ++w) {
            col_warm.tiles[t].org[w].energy = INIT_ORG_E;
            col_warm.tiles[t].org[w].last_credit = 0;
            col_warm.tiles[t].org[w].last_exact = 0;
        }
    }
    check_conservation(col_warm);

    res.warm_gens_to_80.fill(G_ADAPT + 1u);
    for (uint32_t g = 1; g <= G_ADAPT; ++g) {
        if (bottleneck && (g % SLEEP_PERIOD == 0u) && g < G_ADAPT) {
            step_kirby_bottleneck(col_warm, held_tasks, seed ^ 0xAA55AA55u, g, tutor);
        } else {
            step_generation(col_warm, held_tasks, arm, seed ^ 0xAA55AA55u, g, allow_lib);
        }
        if (g <= 20u || (g % 5u == 0u) || g == G_ADAPT) {
            auto cur = evaluate_colony_sealed(col_warm, held_tasks, allow_lib, false, true, label_shuffle);
            res.diagnostic_predictions[2] += uint64_t(N_ISLANDS) * 16 * 64;
            res.diagnostic_label_comparisons[2] += uint64_t(N_ISLANDS) * 16 * 64;
            for (uint32_t i = 0; i < N_ISLANDS; ++i) {
                if (res.warm_gens_to_80[i] > G_ADAPT && cur[i].best_sealed_acc >= 0.80) {
                    res.warm_gens_to_80[i] = g;
                }
            }
        }
    }
    res.phase2b_input_evals = col_warm.total_input_evals;

    auto warm_eval = evaluate_colony_sealed(col_warm, held_tasks, allow_lib, true, true, label_shuffle);
    double sum_w = 0, sum_w2 = 0, sum_w3 = 0, sum_wg = 0;
    for (uint32_t i = 0; i < N_ISLANDS; ++i) {
        double a = warm_eval[i].best_sealed_acc;
        res.warm_per_task_acc[i] = a;
        sum_w += a;
        if (i < 8) sum_w2 += a; else sum_w3 += a;
        if (a >= 0.80) res.warm_solved_80++;
        if (a >= 0.9999) res.warm_solved_100++;
        sum_wg += res.warm_gens_to_80[i];
    }
    res.warm_mean_sealed_acc = sum_w / 16.0;
    res.warm_tier2_acc = sum_w2 / 8.0;
    res.warm_tier3_acc = sum_w3 / 8.0;
    res.warm_mean_gens_to_80 = sum_wg / 16.0;
    res.warm_median_gens_to_80 = median_of_u32(res.warm_gens_to_80);

    if (std::memcmp(&col_cold.lib, &frozen_lib, sizeof(frozen_lib)) ||
        std::memcmp(&col_warm.lib, &frozen_lib, sizeof(frozen_lib)))
        throw std::runtime_error("adaptation changed frozen ROM");
    res.fitness_invocations[1] = col_cold.fitness_invocations;
    res.fitness_invocations[2] = col_warm.fitness_invocations;
    res.teacher_label_comparisons[1] = col_cold.teacher_label_comparisons;
    res.teacher_label_comparisons[2] = col_warm.teacher_label_comparisons;
    res.winners = {tr_eval, cold_eval, warm_eval};
    res.lifecycle_body_truth_tables = semantic_body_calls;
    if (res.lifecycle_body_truth_tables != res.startup_body_truth_tables +
        res.sleep_body_truth_tables + res.discovery_body_truth_tables)
        throw std::runtime_error("semantic VM calls outside accounted phases");
    const std::array<RewriteAudit, 3> audits{col.audit, col_cold.audit, col_warm.audit};
    for (unsigned phase = 0; phase < audits.size(); ++phase) {
        const auto &audit = audits[phase];
        res.phase_rewrite_checks[phase] = audit.checks;
        res.phase_compact_calls[phase] = audit.compact_calls;
        res.phase_compact_changes[phase] = audit.compact_changes;
        res.rewrite.substitutions += audit.substitutions;
        res.rewrite.compact_calls += audit.compact_calls;
        res.rewrite.compact_changes += audit.compact_changes;
        res.rewrite.dce_changes += audit.dce_changes;
        res.rewrite.checks += audit.checks;
        res.rewrite.bit_diffs += audit.bit_diffs;
    }
    res.verify_rewrite_diffs = res.rewrite.bit_diffs;
    for (unsigned phase = 0; phase < 3; ++phase) {
        for (const auto &winner : res.winners[phase]) {
            res.diagnostic_predictions[phase] += winner.diagnostic_predictions;
            res.diagnostic_label_comparisons[phase] += winner.exhaustive_label_comparisons + 16 * 64;
        }
    }
    res.max_tile_drift = std::max({col.max_tile_drift, col_cold.max_tile_drift, col_warm.max_tile_drift});
    res.max_global_drift = std::max({col.max_global_drift, col_cold.max_global_drift, col_warm.max_global_drift});

    auto t_end = std::chrono::steady_clock::now();
    res.wall_seconds = std::chrono::duration<double>(t_end - t_start).count();
    return res;
}

// ============================================================================
// 13. Startup Self-Tests: Bit-Sliced vs Scalar Equivalence & Task Disjointness
// ============================================================================
static void verify_bitsliced_vs_scalar() {
    for (uint32_t op = 0; op < N_PRIM_OPS; ++op) {
        for (uint32_t imm = 0; imm < 16; ++imm) {
            for (int c = 0; c < 4; ++c) {
                Bits4 out = exec_prim_bits4(op, G_GRID256.f0[c], G_GRID256.f1[c], imm, G_GRID256.f0[c]);
                for (int lane = 0; lane < 64; ++lane) {
                    uint32_t idx = c * 64 + lane;
                    uint32_t x = idx & 0xFu, y = (idx >> 4) & 0xFu;
                    uint32_t got = 0;
                    for (int k = 0; k < 4; ++k) if ((out.b[k] >> lane) & 1ULL) got |= (1u << k);
                    uint32_t exp = exec_prim_scalar(op, x, y, imm, x);
                    if (got != exp) {
                        std::cerr << "FATAL: Bit-sliced mismatch op=" << op << " imm=" << imm
                                  << " x=" << x << " y=" << y << " got=" << got << " exp=" << exp << "\n";
                        std::exit(2);
                    }
                }
            }
        }
    }
}

static DisjointReport verify_task_disjointness() {
    DisjointReport dr{};
    std::array<std::array<uint8_t, 4096>, 16> tr_tt{}, ho_tt{};
    for (uint32_t x = 0; x < 4096; ++x) {
        uint32_t A = x & 0xFu, B = (x >> 4) & 0xFu, C = (x >> 8) & 0xFu;
        for (uint32_t i = 0; i < 16; ++i) {
            tr_tt[i][x] = (uint8_t)eval_train_task_scalar(i, A, B, C);
            ho_tt[i][x] = (uint8_t)eval_heldout_task_scalar(i, A, B, C);
        }
    }
    double sum_th = 0.0;
    for (uint32_t i = 0; i < 16; ++i) {
        for (uint32_t j = 0; j < 16; ++j) {
            uint32_t m_th = 0;
            for (uint32_t x = 0; x < 4096; ++x) if (tr_tt[i][x] == ho_tt[j][x]) ++m_th;
            double ov = (double)m_th / 4096.0;
            sum_th += ov;
            if (ov > dr.max_train_heldout_overlap) dr.max_train_heldout_overlap = ov;
            if (i < j) {
                uint32_t m_tt = 0, m_hh = 0;
                for (uint32_t x = 0; x < 4096; ++x) {
                    if (tr_tt[i][x] == tr_tt[j][x]) ++m_tt;
                    if (ho_tt[i][x] == ho_tt[j][x]) ++m_hh;
                }
                dr.max_train_train_overlap = std::max(dr.max_train_train_overlap, (double)m_tt / 4096.0);
                dr.max_heldout_heldout_overlap = std::max(dr.max_heldout_heldout_overlap, (double)m_hh / 4096.0);
            }
        }
    }
    dr.mean_train_heldout_overlap = sum_th / 256.0;
    if (dr.max_train_heldout_overlap >= 0.35) {
        std::cerr << "FATAL: Task disjointness gate failed! max_overlap=" << dr.max_train_heldout_overlap << "\n";
        std::exit(3);
    }
    return dr;
}

[[maybe_unused]] static void write_json_array_d(std::ostream &os, const std::array<double, N_ISLANDS> &a) {
    os << "[";
    for (uint32_t i = 0; i < N_ISLANDS; ++i) {
        if (i) os << ", ";
        os << std::fixed << std::setprecision(10) << a[i];
    }
    os << "]";
}

[[maybe_unused]] static void write_json_array_u(std::ostream &os, const std::array<uint32_t, N_ISLANDS> &a) {
    os << "[";
    for (uint32_t i = 0; i < N_ISLANDS; ++i) {
        if (i) os << ", ";
        os << a[i];
    }
    os << "]";
}

template<class T>
static void write_array(std::ostream &out, const T &values) {
    out << '[';
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out << ',';
        out << values[i];
    }
    out << ']';
}

static void write_cell(const RunResult &r, std::ostream &out) {
    out << std::setprecision(17);
    out << "{\"arm_name\":\"" << r.arm_name << "\",\"arm_id\":" << r.arm_id
        << ",\"seed\":" << r.seed << ",\"label_shuffle\":" << (r.label_shuffle ? "true" : "false")
        << ",\"train_generations\":" << G_TRAIN << ",\"adapt_generations\":" << G_ADAPT
        << ",\"censor\":" << G_ADAPT + 1
        << ",\"library_bytes\":" << sizeof(ColonyLibrary)
        << ",\"library_slots\":" << r.lib_active_slots
        << ",\"discovered_blocks\":" << r.lib_gt_blocks_discovered
        << ",\"depth2_slots\":" << r.lib_depth2_slots
        << ",\"rom_sha256\":\"" << r.frozen_lib_hash << "\""
        << ",\"rom_frozen_epoch_ns\":" << r.rom_frozen_epoch_ns
        << ",\"heldout_first_epoch_ns\":" << r.heldout_first_epoch_ns
        << ",\"max_train_heldout_overlap\":" << r.disjointness.max_train_heldout_overlap
        << ",\"mean_train_heldout_overlap\":" << r.disjointness.mean_train_heldout_overlap
        << ",\"max_tile_drift\":" << r.max_tile_drift << ",\"max_global_drift\":" << r.max_global_drift
        << ",\"substitutions_live\":" << r.total_rewrites
        << ",\"substitutions_all\":" << r.rewrite.substitutions
        << ",\"dce_changes\":" << r.rewrite.dce_changes
        << ",\"compact_calls\":" << r.rewrite.compact_calls
        << ",\"compact_changes\":" << r.rewrite.compact_changes
        << ",\"rewrite_checks\":" << r.rewrite.checks
        << ",\"rewrite_bit_diffs\":" << r.rewrite.bit_diffs
        << ",\"startup_body_truth_tables\":" << r.startup_body_truth_tables
        << ",\"sleep_body_truth_tables\":" << r.sleep_body_truth_tables
        << ",\"discovery_body_truth_tables\":" << r.discovery_body_truth_tables
        << ",\"lifecycle_body_truth_tables\":" << r.lifecycle_body_truth_tables
        << ",\"total_diagnostic_vm_predictions\":"
        << (r.lifecycle_body_truth_tables * 256 + r.rewrite.checks * 4096 * 2 +
            std::accumulate(r.diagnostic_predictions.begin(), r.diagnostic_predictions.end(), uint64_t(0)))
        << ",\"rewrite_domain_inputs\":4096"
        << ",\"wall_seconds\":" << r.wall_seconds
        << ",\"warm_zeroshot_acc\":" << r.warm_zeroshot_acc
        << ",\"occupancy\":";
    write_array(out, r.occupancy);
    out << ",\"fitness_predictions\":";
    write_array(out, std::array<uint64_t, 3>{r.phase1_input_evals, r.phase2a_input_evals, r.phase2b_input_evals});
    out << ",\"fitness_invocations\":";
    write_array(out, r.fitness_invocations);
    out << ",\"teacher_label_comparisons\":";
    write_array(out, r.teacher_label_comparisons);
    out << ",\"phase_compact_calls\":";
    write_array(out, r.phase_compact_calls);
    out << ",\"phase_compact_changes\":";
    write_array(out, r.phase_compact_changes);
    out << ",\"phase_rewrite_checks\":";
    write_array(out, r.phase_rewrite_checks);
    out << ",\"diagnostic_predictions\":";
    write_array(out, r.diagnostic_predictions);
    out << ",\"diagnostic_label_comparisons\":";
    write_array(out, r.diagnostic_label_comparisons);
    out << ",\"cold_gens_to_80\":";
    write_array(out, r.cold_gens_to_80);
    out << ",\"warm_gens_to_80\":";
    write_array(out, r.warm_gens_to_80);
    out << ",\"winners\":[";
    for (unsigned phase = 0; phase < 3; ++phase) {
        if (phase) out << ',';
        out << '[';
        for (unsigned task = 0; task < N_ISLANDS; ++task) {
            if (task) out << ',';
            const auto &winner = r.winners[phase][task];
            out << "{\"sealed_correct\":" << int(winner.best_sealed_acc * 64)
                << ",\"full_domain_correct\":";
            if (r.label_shuffle) out << "null";
            else out << winner.exhaustive_matches;
            out << ",\"active_codons\":" << winner.best_L_germ
                << ",\"causal_codons_sealed\":" << winner.best_L_germ_causal
                << ",\"unrolled_ops\":" << winner.best_L_eff_unrolled
                << ",\"causal_ops_sealed\":" << winner.best_L_eff_causal
                << ",\"genome\":";
            write_array(out, winner.genome);
            out << '}';
        }
        out << ']';
    }
    out << "]}\n";
}

static void self_test() {
    verify_bitsliced_vs_scalar();
    Colony colony;
    init_colony_random(colony, 909003u, false);
    const uint32_t body[L_MAX] = {
        pack_codon(2, 2, 0, 1, 0),
        pack_codon(8, 3, 0, 0, 0),
        pack_codon(5, 0, 2, 3, 0),
        pack_codon(7, 3, 3, 0, 12)
    };
    const auto window = extract_window(body, 0, 3, &colony.lib, true);
    if (!window.valid) throw std::runtime_error("stress window extraction failed");
    auto &entry = colony.lib.entries[0];
    std::copy_n(window.body, LIB_BODY_MAX, entry.body);
    entry.len = window.len;
    entry.depth = window.depth;
    entry.arity = window.arity;
    entry.unrolled_ops = window.unrolled_ops;
    set_entry_sem_hash(entry, window.sem_hash);
    add_random_macro_batch(colony, 909003u, 50, LIB_MAX - 1);
    if (lib_active_count(colony.lib) != LIB_MAX) throw std::runtime_error("stress ROM not full");
    const auto frozen = colony.lib;
    for (uint32_t i = 0; i < LIB_MAX; ++i) {
        auto &org = colony.tiles[i].org[0];
        org.last_exact = 64;
        std::copy_n(body, L_MAX, org.genome);
        org.genome[4] = pack_codon(N_PRIM_OPS + i, 3, 0, 1, 0);
    }
    run_stitch_sleep(colony, 909003u, 50);
    if (std::memcmp(&frozen, &colony.lib, sizeof(frozen)) || colony.audit.bit_diffs ||
        !colony.audit.substitutions || !colony.audit.dce_changes || !colony.audit.compact_changes)
        throw std::runtime_error("full-library stress failed");
    check_conservation(colony);
    std::cout << "{\"slots\":" << lib_active_count(frozen)
              << ",\"rom_unchanged\":true,\"substitutions\":" << colony.audit.substitutions
              << ",\"dce_changes\":" << colony.audit.dce_changes
              << ",\"compact_calls\":" << colony.audit.compact_calls
              << ",\"compact_changes\":" << colony.audit.compact_changes
              << ",\"checks\":" << colony.audit.checks
              << ",\"bit_diffs\":" << colony.audit.bit_diffs
              << ",\"domain_inputs\":4096}\n";
}

} // namespace w4a1

int main(int argc, char **argv) {
    using namespace w4a1;
    try {
        if (argc == 2 && std::string(argv[1]) == "self-test") {
            self_test();
            return 0;
        }
        if (argc != 6 && argc != 17)
            throw std::runtime_error("usage: stitch_w6 self-test | ARM SEED true|shuffle ROM JSON [11 occupancy counts]");
        unsigned arm = std::stoul(argv[1]);
        unsigned long seed = std::stoul(argv[2]);
        std::string mode = argv[3];
        if (arm > ARM6_MATCHED_RANDOM || seed == 0 || seed > UINT32_MAX ||
            (mode != "true" && mode != "shuffle") ||
            (arm == ARM6_MATCHED_RANDOM) != (argc == 17))
            throw std::runtime_error("invalid arm, seed, mode or occupancy length");
        std::array<uint32_t, 11> occupancy{};
        for (int i = 6; i < argc; ++i) occupancy[i - 6] = std::stoul(argv[i]);
        auto result = run_single_arm_seed(ArmId(arm), seed, mode == "shuffle", argv[4], occupancy);
        std::ofstream out(argv[5]);
        write_cell(result, out);
        out.close();
        if (!out) throw std::runtime_error("failed to retain cell result");
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
