/*
 * bdvp8_c2_spec.h  --  Thronglet Crucible v2 "The Hard World"
 * BDVP-8 / Compositional Crucible v2: frozen integer specification, version 2.0.0 (frozen 2026-12-06)
 *
 * One header shared by the CPU reference (spec/bdvp8_cpu_ref.cpp) and the GC-C2 silicon port
 * (Worker 2, tmux thronglet-v2-silicon).  Everything that affects evolution is in this file.
 *
 * Rules kept by this header
 *   - integers only, no division or modulo anywhere (multiply-high by 16-bit constants instead);
 *   - every random draw is a pure function rng(seed, gen, tile, slot, purpose, ctr) (counter based);
 *   - per-tile update reads only its own tile state plus ONE migration inbox (from its donor tile);
 *   - energy is an integer ledger, conserved globally: sum(energy) + sum(reservoir) + sum(escrow) == E_TOTAL;
 *   - nothing is pre-wired: output registers start with per-stage nuisance, genomes start random;
 *   - sender bank = codons 0..15 (bank A), receiver bank = codons 16..31 (bank B), never mixed.
 *
 * Economy (per tile): claim = U_SOLO/n + (credit_avg >> GSH); pay shift-scaled to the reservoir; metabolism
 * M_BASE + (ops >> OPS_SH) + (chirp >> CHIRP_SH) back to the reservoir; energy 0 -> starvation death; hazard
 * 2^-HAZ_LOG2; tested parents (age >= 1, e >= THETA) chosen by income EMA give birth; phase B = local births
 * first, then one migrant from the island-ring donor tile takes a still-free slot (else its escrow is banked).
 * Tile budget (per tile, 6 worker slots): genome 6*32*2 = 384 B, agent words 6*16*4 = 384 B,
 * world table 256 B, train list 192 B, offer 80 B, LUTs < 64 B  ->  < 1.5 KiB of the 160 KiB allowance.
 * 2,432 tiles * 6 slots = 14,592 organisms; 8 islands * 304 tiles; islands never exchange.
 */
#ifndef BDVP8_C2_SPEC_H
#define BDVP8_C2_SPEC_H
#include <stdint.h>

#define BDVP8_SPEC_VERSION      0x00020000u
#define BDVP8_N_TILES           2432u
#define BDVP8_SLOTS             6u
#define BDVP8_N_ISLANDS         8u
#define BDVP8_ISLAND_TILES      304u          /* 2432 / 8 */
#define BDVP8_CODONS            32u           /* 0..15 sender bank A, 16..31 receiver bank B */
#define BDVP8_BANK              16u
#define BDVP8_K_MAX             8u
#define BDVP8_NTRAIN            192u          /* 256 referents - 64 held out */
#define BDVP8_MEME_CODONS       4u            /* Meme64 = 4 codons x 16 bit = 64 bit */

/* ---------------- opcodes (codon = op[3:0] d[6:4] s1[9:7] s2[12:10] imm3[15:13]) ----------- */
enum {
  OP_NOP = 0, OP_MOV, OP_MOVI, OP_AND, OP_OR, OP_XOR, OP_ADD, OP_SUB,
  OP_NOT, OP_ROTL, OP_SHR, OP_ANDI, OP_XORI, OP_SHL, OP_EQ, OP_ANDX
};
/* Registers are 4-bit (nibble machine), 8 registers:
 *   r0 = output (initialised every stage with per-stage NUISANCE, so silence is noise, not zero),
 *   r1 = input A, r2 = input B, r3 = Belnap gate (0xF normal stage, 0x0 shocked stage),
 *   r4..r7 = state: zero at episode start and PERSISTENT across the k stages of an episode
 *            (the 16-bit delayed memory register H).
 * Sender:   r1 = cue a (0 under NEITHER, random decoy under BOTH), r2 = Belnap code, message m = r0.
 * Receiver: r1 = message m, r2 = own lock cue b, action y = r0.
 * OP_ANDX: d = d XOR (s1 AND s2) (and-accumulate).
 * imm4 for MOVI/ANDI/XORI = ((s2 & 1) << 3) | imm3 ; shift/rotate amount = imm3 & 3.            */

/* Belnap-4 code (told_true | told_false<<1) */
#define BEL_NEITHER 0u
#define BEL_TRUE    1u
#define BEL_FALSE   2u   /* reserved, not emitted in v2.0 */
#define BEL_BOTH    3u

/* ---------------- configuration (part of the frozen state; hashed into every receipt) -------- */
typedef struct {
  uint32_t seed;
  uint32_t k_early, k_late, k_switch_gen;   /* staged lock depth: k_early until k_switch_gen, then k_late */
  uint32_t shock_log2;      /* a stage is shocked with prob 2^-shock_log2 */
  uint32_t mute;            /* 1 = message forced to 0 (Mute Test)          */
  uint32_t frozen;          /* 1 = no births, no migration, no hazard, no meme (frozen-genome branch) */
  uint32_t lookup_arm;      /* CPU-only control: 1 = structured lookup genomes (not part of silicon) */
  uint32_t meme_mode;       /* 0 off, 1 unconditional (W2 original), 2 surprise-gated + revert   */
  uint32_t regime_every_log2; /* 0 = no regime shocks; else kappa_b re-drawn every 2^n gens       */
  /* economy */
  uint32_t E0, R0, CAP, THETA, E_CHILD, TAX, THETA_MIG;
  uint32_t U_SOLO, GSH, M_BASE, OPS_SH, CHIRP_SH, HAZ_LOG2, MIG_LOG2, REC_LOG2;
  uint32_t STAGE_EXACT, STAGE_LURE, VAULT_PER_STAGE, MEME_COST, SHOCKFAIL_MIN, PARTIAL_MUL;
} bdvp8_cfg;

static inline bdvp8_cfg bdvp8_default_cfg(uint32_t seed) {
  bdvp8_cfg c;
  c.seed = seed; c.k_early = 8; c.k_late = 8; c.k_switch_gen = 0; c.shock_log2 = 3;   /* k = 8 throughout */
  c.mute = 0; c.frozen = 0; c.lookup_arm = 0; c.meme_mode = 0; c.regime_every_log2 = 0;
  c.E0 = 300; c.R0 = 6000; c.CAP = 600; c.THETA = 250; c.E_CHILD = 150; c.TAX = 30; c.THETA_MIG = 250;
  c.U_SOLO = 96; c.GSH = 1; c.M_BASE = 60; c.OPS_SH = 8; c.CHIRP_SH = 4; c.HAZ_LOG2 = 4; c.MIG_LOG2 = 1;
  c.REC_LOG2 = 2; c.STAGE_EXACT = 16; c.STAGE_LURE = 5; c.VAULT_PER_STAGE = 2; c.MEME_COST = 8;
  c.SHOCKFAIL_MIN = 2; c.PARTIAL_MUL = 2;
  return c;
}

/* ---------------- RNG: counter-based, stateless ---------------------------------------------- */
static inline uint32_t bdvp8_mix32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x;
}
enum { P_INIT = 1, P_PLAY, P_HAZ, P_BIRTH, P_MUT, P_REC, P_MIG, P_MEME, P_WORLD, P_EVAL, P_SPLIT };
static inline uint32_t bdvp8_rng(uint32_t seed, uint32_t gen, uint32_t tile, uint32_t slot,
                                 uint32_t purpose, uint32_t ctr) {
  uint32_t h = bdvp8_mix32(seed ^ 0x9E3779B1u);
  h = bdvp8_mix32(h ^ (gen * 0xC2B2AE35u));
  h = bdvp8_mix32(h ^ (tile * 0x85EBCA6Bu) ^ (slot << 24));
  h = bdvp8_mix32(h ^ (purpose * 0x27D4EB2Du) ^ (ctr * 0x165667B1u));
  return h;
}
static inline uint32_t bdvp8_pop4(uint32_t x) { x &= 15u; return (x & 1u) + ((x >> 1) & 1u) + ((x >> 2) & 1u) + (x >> 3); }
static inline uint32_t bdvp8_rotl4(uint32_t x, uint32_t r) { r &= 3u; x &= 15u; return ((x << r) | (x >> (4u - r))) & 15u; }

/* ---------------- world ------------------------------------------------------------------------
 * Base law:  T0(a, b) = (a AND b) XOR rotl1(a)          (three ISA primitives composed; non-affine)
 * Gauge (hidden, per seed / per regime): a' = a ^ ka, b' = b ^ kb, y = T0(a', b') ^ ky
 * Stage target: shocked stage -> y* = 0 (ABSTAIN);
 *               normal stage  -> y* = T0(a', b') ^ ky ^ mem,  mem = bit0 of a'_{t-1} if stage t-1 was
 *               normal (else 0; mem = 0 at t = 0).  The delayed bit makes memory NECESSARY: a memoryless
 *               policy is capped at 50% exact on every stage t >= 1 with a normal predecessor.
 * Held-out split H (64 of 256 referents): (a, b) is held out iff ((b ^ sigma[a]) & 12) == 0, sigma a
 * per-seed permutation of 0..15 -> every a and every b keeps 12 training partners.                  */
typedef struct {
  uint8_t  T[256];        /* T[a | b<<4] = T0(a^ka, b^kb) ^ ky   (gauge applied)                  */
  uint8_t  heldout[256];  /* 1 = held out                                                          */
  uint8_t  train_list[BDVP8_NTRAIN]; /* referent indices of training referents, ascending           */
  uint8_t  ka, kb, ky, sigma[16];
} bdvp8_world;

static inline uint32_t bdvp8_T0(uint32_t a, uint32_t b) { return ((a & b) ^ bdvp8_rotl4(a, 1)) & 15u; }

static inline void bdvp8_world_build(bdvp8_world *w, uint32_t seed, uint32_t regime) {
  uint32_t r = bdvp8_rng(seed, regime, 0, 0, P_WORLD, 0);
  w->ka = (uint8_t)(r & 15u); w->kb = (uint8_t)((r >> 4) & 15u); w->ky = (uint8_t)((r >> 8) & 15u);
  /* sigma: Fisher-Yates with multiply-high (no modulo); fixed per seed (regime 0 stream) */
  uint32_t i, n = 0;
  for (i = 0; i < 16u; i++) w->sigma[i] = (uint8_t)i;
  for (i = 15u; i > 0u; i--) {
    uint32_t q = bdvp8_rng(seed, 0, 0, 0, P_SPLIT, i) & 0xFFFFu;
    uint32_t j = (q * (i + 1u)) >> 16;
    uint8_t t = w->sigma[i]; w->sigma[i] = w->sigma[j]; w->sigma[j] = t;
  }
  for (i = 0; i < 256u; i++) {
    uint32_t a = i & 15u, b = i >> 4;
    w->T[i] = (uint8_t)(bdvp8_T0(a ^ w->ka, b ^ w->kb) ^ w->ky);
    w->heldout[i] = (uint8_t)(((b ^ w->sigma[a]) & 12u) == 0u);
    if (!w->heldout[i]) w->train_list[n++] = (uint8_t)i;
  }
}

/* ---------------- interpreter ------------------------------------------------------------------ */
static inline uint32_t bdvp8_imm4(uint32_t c) { return (((c >> 10) & 1u) << 3) | (c >> 13); }
/* runs 16 codons of one bank on reg[8]; returns number of executed non-NOP codons */
static inline uint32_t bdvp8_run_bank(const uint16_t *bank, uint8_t *reg) {
  uint32_t i, ops = 0;
  for (i = 0; i < BDVP8_BANK; i++) {
    uint32_t c = bank[i], op = c & 15u, d = (c >> 4) & 7u, s1 = reg[(c >> 7) & 7u], s2 = reg[(c >> 10) & 7u];
    uint32_t sh = (c >> 13) & 3u, v;
    switch (op) {
      case OP_NOP:  continue;
      case OP_MOV:  v = s1; break;
      case OP_MOVI: v = bdvp8_imm4(c); break;
      case OP_AND:  v = s1 & s2; break;
      case OP_OR:   v = s1 | s2; break;
      case OP_XOR:  v = s1 ^ s2; break;
      case OP_ADD:  v = s1 + s2; break;
      case OP_SUB:  v = s1 - s2; break;
      case OP_NOT:  v = ~s1; break;
      case OP_ROTL: v = bdvp8_rotl4(s1, sh); break;
      case OP_SHR:  v = s1 >> sh; break;
      case OP_ANDI: v = s1 & bdvp8_imm4(c); break;
      case OP_XORI: v = s1 ^ bdvp8_imm4(c); break;
      case OP_SHL:  v = s1 << sh; break;
      case OP_EQ:   v = 0u - (uint32_t)(s1 == s2); break;
      default:      v = reg[d] ^ (s1 & s2); break;           /* OP_ANDX: d ^= s1 & s2 (and-accumulate) */
    }
    reg[d] = (uint8_t)(v & 15u); ops++;
  }
  return ops;
}

/* ---------------- tile state -------------------------------------------------------------------- */
typedef struct {
  uint16_t genome[BDVP8_SLOTS][BDVP8_CODONS];
  uint32_t energy[BDVP8_SLOTS];
  uint32_t age[BDVP8_SLOTS];
  uint32_t ema_fast[BDVP8_SLOTS], ema_slow[BDVP8_SLOTS];   /* Q4 income EMAs (shift 1 and 4)     */
  uint32_t income[BDVP8_SLOTS];                             /* signalling claim paid this gen     */
  uint32_t shadow_valid[BDVP8_SLOTS], shadow_off[BDVP8_SLOTS], shadow_inc[BDVP8_SLOTS];
  uint16_t shadow[BDVP8_SLOTS][BDVP8_MEME_CODONS];
  uint32_t alive;            /* bit mask of living slots                                           */
  uint32_t reservoir;
  /* counters (part of the digest) */
  uint32_t births, starved, hazard_deaths, mig_in, meme_up, meme_revert, escrow_returned;
} bdvp8_tile;

typedef struct {               /* migration offer posted by a donor tile (escrowed energy)          */
  uint32_t valid, energy;
  uint16_t genome[BDVP8_CODONS];
} bdvp8_offer;

/* per-generation per-slot scratch, not part of persistent state */
typedef struct {
  uint32_t credit[BDVP8_SLOTS], ops[BDVP8_SLOTS], chirp[BDVP8_SLOTS], shockfail[BDVP8_SLOTS];
  uint32_t partners[BDVP8_SLOTS];
  uint32_t stages_exact, stages_scored;   /* non-shock stage exact count (diagnostic)              */
} bdvp8_scratch;

static inline uint32_t bdvp8_popcount32(uint32_t x) {
  x = x - ((x >> 1) & 0x55555555u); x = (x & 0x33333333u) + ((x >> 2) & 0x33333333u);
  x = (x + (x >> 4)) & 0x0F0F0F0Fu; return (x * 0x01010101u) >> 24;
}
/* WT[p] ~ 64/p for p = partners (0..5): averages credit over partners without division */
static const uint32_t BDVP8_WT[6] = { 0u, 64u, 32u, 21u, 16u, 13u };
/* SOLO[n] = U_SOLO/n computed by multiply-high with this Q16 reciprocal table (n = 0..6)          */
static const uint32_t BDVP8_RECIP_Q16[7] = { 0u, 65536u, 32768u, 21846u, 16384u, 13108u, 10923u };

/* ---------------- one pair episode -------------------------------------------------------------- */
/* lookup-arm genome (CPU-only control) is passed through lut != 0: S[16] nibbles, D[256] nibbles     */
typedef struct { uint8_t S[16]; uint8_t D[256]; } bdvp8_lut;

typedef struct { uint32_t credit, sops, rops, chirp, shockfail, exact, scored, vault; } bdvp8_ep;

/* draws: stage t of the episode uses rng(seed, gen, tile, pairkey, P_PLAY, ctr0 + t*4 + {0..3})   */
static inline bdvp8_ep bdvp8_episode(const bdvp8_cfg *cf, const bdvp8_world *w, uint32_t k,
                                     const uint16_t *gs, const uint16_t *gr,
                                     const bdvp8_lut *ls, const bdvp8_lut *lr,
                                     uint32_t gen, uint32_t tile, uint32_t pairkey, uint32_t ctr0,
                                     uint32_t purpose, const uint8_t *ref_override /* k entries or 0 */) {
  bdvp8_ep e = {0, 0, 0, 0, 0, 0, 0, 0};
  uint8_t sreg[8], rreg[8];
  uint32_t t, all_exact = 1u, prev_mem = 0u, lr_mem = 0u;
  for (t = 0; t < 8u; t++) { sreg[t] = 0; rreg[t] = 0; }
  for (t = 0; t < k; t++) {
    uint32_t r0 = bdvp8_rng(cf->seed, gen, tile, pairkey, purpose, ctr0 + t * 4u + 0u);
    uint32_t r1 = bdvp8_rng(cf->seed, gen, tile, pairkey, purpose, ctr0 + t * 4u + 1u);
    uint32_t ref = ref_override ? ref_override[t] : w->train_list[((r0 & 0xFFFFu) * BDVP8_NTRAIN) >> 16];
    uint32_t a = ref & 15u, b = ref >> 4;
    uint32_t shocked = ((r1 & ((1u << cf->shock_log2) - 1u)) == 0u);
    uint32_t bel = shocked ? (((r1 >> 8) & 1u) ? BEL_BOTH : BEL_NEITHER) : BEL_TRUE;
    uint32_t gate = shocked ? 0u : 15u;
    uint32_t a_seen = (bel == BEL_TRUE) ? a : ((bel == BEL_BOTH) ? ((r1 >> 12) & 15u) : 0u);
    uint32_t m, y, target;
    /* sender */
    if (ls) { m = ls->S[a_seen] & 15u; e.sops += 4u; }
    else {
      sreg[0] = (uint8_t)((r1 >> 16) & 15u); sreg[1] = (uint8_t)a_seen; sreg[2] = (uint8_t)bel; sreg[3] = (uint8_t)gate;
      e.sops += bdvp8_run_bank(gs, sreg);
      m = sreg[0] & 15u;
    }
    if (cf->mute) m = 0u;
    e.chirp += bdvp8_pop4(m);
    /* receiver */
    if (lr) {
      y = (lr->D[m | (b << 4)] ^ (lr_mem & 1u)) & gate; lr_mem = m & gate; e.rops += 4u;
    } else {
      rreg[0] = (uint8_t)((r1 >> 20) & 15u); rreg[1] = (uint8_t)m; rreg[2] = (uint8_t)b; rreg[3] = (uint8_t)gate;
      e.rops += bdvp8_run_bank(gr, rreg);
      y = rreg[0] & 15u;
    }
    /* world */
    target = shocked ? 0u : ((w->T[ref] ^ prev_mem) & 15u);
    prev_mem = shocked ? 0u : ((a ^ w->ka) & 1u);
    if (y == target) { e.credit += cf->STAGE_EXACT; if (!shocked) e.exact++; }
    else {
      all_exact = 0u;
      if (shocked) e.shockfail++;
      if (y == b) e.credit += cf->STAGE_LURE;                       /* deceptive lure: echo own cue */
      else        e.credit += cf->PARTIAL_MUL * bdvp8_pop4(~(y ^ target)); /* partial: matching bits */
    }
    if (!shocked) e.scored++;
  }
  if (all_exact) { e.credit += cf->VAULT_PER_STAGE * k; e.vault = 1u; }
  return e;
}

/* ---------------- mutation ---------------------------------------------------------------------- */
static inline void bdvp8_mutate(uint16_t *g, uint32_t seed, uint32_t gen, uint32_t tile, uint32_t slot, uint32_t salt) {
  uint32_t r = bdvp8_rng(seed, gen, tile, slot, P_MUT, salt);
  uint32_t nm = ((r & 7u) < 4u) ? 0u : (((r & 7u) == 7u) ? 2u : 1u);   /* 0/1/2 with 1/2,3/8,1/8 (mean 0.625) */
  uint32_t i;
  for (i = 0; i < nm; i++) {
    uint32_t q = bdvp8_rng(seed, gen, tile, slot, P_MUT, salt + 1u + i);
    uint32_t idx = q & 31u, kind = (q >> 5) & 7u, v = q >> 16, c = g[idx];
    switch (kind) {
      case 0: c = (c & ~0x000Fu) | (v & 0x000Fu); break;            /* op            */
      case 1: c = (c & ~0x0070u) | ((v << 4) & 0x0070u); break;     /* d             */
      case 2: c = (c & ~0x0380u) | ((v << 7) & 0x0380u); break;     /* s1            */
      case 3: c = (c & ~0x1C00u) | ((v << 10) & 0x1C00u); break;    /* s2 / imm bit3 */
      case 4: c = (c & ~0xE000u) | ((v << 13) & 0xE000u); break;    /* imm3 / shift  */
      default: c = v & 0xFFFFu; break;                               /* fresh codon   */
    }
    g[idx] = (uint16_t)c;
  }
}

/* ---------------- one generation, phase A (per tile; offer_out posted for the exchange) ---------- */
static inline uint32_t bdvp8_lowest_free(uint32_t alive) {
  uint32_t i; for (i = 0; i < BDVP8_SLOTS; i++) if (!((alive >> i) & 1u)) return i; return BDVP8_SLOTS;
}
static inline uint32_t bdvp8_k_at(const bdvp8_cfg *cf, uint32_t gen) { return gen < cf->k_switch_gen ? cf->k_early : cf->k_late; }

static inline void bdvp8_tile_phaseA(const bdvp8_cfg *cf, const bdvp8_world *w, bdvp8_tile *T,
                                     bdvp8_lut *lut /* [6] or 0 */, uint32_t gen, uint32_t tile,
                                     bdvp8_offer *offer_out, bdvp8_lut *offer_lut /* CPU-only, may be 0 */,
                                     bdvp8_scratch *S) {
  uint32_t i, j, n = bdvp8_popcount32(T->alive), k = bdvp8_k_at(cf, gen);
  for (i = 0; i < BDVP8_SLOTS; i++) { S->credit[i] = 0; S->ops[i] = 0; S->chirp[i] = 0; S->shockfail[i] = 0; S->partners[i] = 0; }
  S->stages_exact = 0; S->stages_scored = 0;
  /* 1. play: every ordered pair of living slots, one episode */
  for (i = 0; i < BDVP8_SLOTS; i++) for (j = 0; j < BDVP8_SLOTS; j++) {
    if (i == j || !((T->alive >> i) & 1u) || !((T->alive >> j) & 1u)) continue;
    bdvp8_ep e = bdvp8_episode(cf, w, k, &T->genome[i][0], &T->genome[j][BDVP8_BANK],
                               lut ? &lut[i] : 0, lut ? &lut[j] : 0, gen, tile, i * 8u + j, 0u, P_PLAY, 0);
    S->credit[i] += e.credit; S->credit[j] += e.credit;
    S->ops[i] += e.sops; S->ops[j] += e.rops; S->chirp[i] += e.chirp;
    S->shockfail[j] += e.shockfail; S->partners[i]++; S->partners[j]++;
    S->stages_exact += e.exact; S->stages_scored += e.scored;
  }
  /* 2. pay from the tile reservoir, shift-scaled so total pay <= reservoir */
  {
    uint32_t claim[BDVP8_SLOTS], sum = 0, sh = 0, solo = (cf->U_SOLO * BDVP8_RECIP_Q16[n]) >> 16;
    for (i = 0; i < BDVP8_SLOTS; i++) {
      claim[i] = 0;
      if (!((T->alive >> i) & 1u)) continue;
      uint32_t p = S->partners[i] >> 1;          /* each partner counted twice (both roles)        */
      uint32_t cw = (S->credit[i] * BDVP8_WT[p]) >> 6;
      claim[i] = solo + (cw >> cf->GSH); sum += claim[i];
    }
    while (sh < 31u && (sum >> sh) > T->reservoir) sh++;
    for (i = 0; i < BDVP8_SLOTS; i++) {
      if (!((T->alive >> i) & 1u)) { T->income[i] = 0; continue; }
      uint32_t pay = claim[i] >> sh, room = cf->CAP - T->energy[i];
      if (pay > room) pay = room;
      T->energy[i] += pay; T->reservoir -= pay; T->income[i] = pay;
      T->age[i] += 1u;                                   /* has now been tested once more          */
      T->ema_fast[i] = T->ema_fast[i] - (T->ema_fast[i] >> 1) + ((pay << 4) >> 1);
      T->ema_slow[i] = T->ema_slow[i] - (T->ema_slow[i] >> 4) + ((pay << 4) >> 4);
    }
  }
  /* 3. metabolise: base + executed ops + chirp popcount, paid into the reservoir; starvation death */
  for (i = 0; i < BDVP8_SLOTS; i++) {
    if (!((T->alive >> i) & 1u)) continue;
    uint32_t m = cf->M_BASE + (S->ops[i] >> cf->OPS_SH) + (S->chirp[i] >> cf->CHIRP_SH);
    uint32_t d = m < T->energy[i] ? m : T->energy[i];
    T->energy[i] -= d; T->reservoir += d;
    if (T->energy[i] == 0u) { T->alive &= ~(1u << i); T->starved++; }
  }
  if (cf->frozen) { offer_out->valid = 0; offer_out->energy = 0; return; }
  /* 4. hazard */
  for (i = 0; i < BDVP8_SLOTS; i++) {
    if (!((T->alive >> i) & 1u)) continue;
    uint32_t r = bdvp8_rng(cf->seed, gen, tile, i, P_HAZ, 0);
    if ((r & ((1u << cf->HAZ_LOG2) - 1u)) == 0u) {
      T->reservoir += T->energy[i]; T->energy[i] = 0; T->alive &= ~(1u << i); T->hazard_deaths++;
    }
  }
  /* 5. Meme64 horizontal exchange (receiver bank blocks of 4 codons) */
  if (cf->meme_mode && !lut) {
    uint32_t donor = BDVP8_SLOTS, best = 0;
    for (i = 0; i < BDVP8_SLOTS; i++)
      if (((T->alive >> i) & 1u) && T->age[i] >= 1u && T->energy[i] > best) { best = T->energy[i]; donor = i; }
    for (i = 0; i < BDVP8_SLOTS; i++) {
      if (!((T->alive >> i) & 1u) || T->age[i] < 1u) continue;
      if (cf->meme_mode == 2u && T->shadow_valid[i]) {          /* critical adoption: drop on failure */
        if (T->income[i] < T->shadow_inc[i]) {
          uint32_t q; for (q = 0; q < BDVP8_MEME_CODONS; q++)
            T->genome[i][BDVP8_BANK + T->shadow_off[i] * 4u + q] = T->shadow[i][q];
          T->meme_revert++;
        }
        T->shadow_valid[i] = 0; continue;
      }
      uint32_t r = bdvp8_rng(cf->seed, gen, tile, i, P_MEME, 0), trig;
      if (cf->meme_mode == 1u) trig = ((r & 7u) == 0u);
      else trig = ((T->ema_fast[i] << 3) < (T->ema_slow[i] * 7u)) || (S->shockfail[i] >= cf->SHOCKFAIL_MIN);
      if (!trig || donor == BDVP8_SLOTS || donor == i || T->energy[i] <= cf->MEME_COST) continue;
      uint32_t off = (r >> 8) & 3u, q;
      for (q = 0; q < BDVP8_MEME_CODONS; q++) {
        T->shadow[i][q] = T->genome[i][BDVP8_BANK + off * 4u + q];
        T->genome[i][BDVP8_BANK + off * 4u + q] = T->genome[donor][BDVP8_BANK + off * 4u + q];
      }
      T->energy[i] -= cf->MEME_COST; T->reservoir += cf->MEME_COST; T->meme_up++;
      if (cf->meme_mode == 2u) { T->shadow_valid[i] = 1u; T->shadow_off[i] = off; T->shadow_inc[i] = T->income[i]; }
    }
  }
  /* 6. post a migration offer (escrow paid now; it always leaves this tile) */
  offer_out->valid = 0; offer_out->energy = 0;
  {
    uint32_t r = bdvp8_rng(cf->seed, gen, tile, 0, P_MIG, 0), p = BDVP8_SLOTS, best = 0;
    if ((r & ((1u << cf->MIG_LOG2) - 1u)) == 0u) {
      for (i = 0; i < BDVP8_SLOTS; i++)
        if (((T->alive >> i) & 1u) && T->age[i] >= 1u && T->energy[i] >= cf->THETA_MIG && T->ema_slow[i] + 1u > best) { best = T->ema_slow[i] + 1u; p = i; }
      if (p != BDVP8_SLOTS) {
        T->energy[p] -= cf->E_CHILD;
        offer_out->valid = 1u; offer_out->energy = cf->E_CHILD;
        for (i = 0; i < BDVP8_CODONS; i++) offer_out->genome[i] = T->genome[p][i];
        bdvp8_mutate(offer_out->genome, cf->seed, gen, tile, 7u, 0u);
        if (lut && offer_lut) offer_lut[0] = lut[p];   /* CPU-only lookup control migrates its tables */
      }
    }
  }
}

static inline void bdvp8_tile_births(const bdvp8_cfg *cf, bdvp8_tile *T, bdvp8_lut *lut, uint32_t gen, uint32_t tile) {
  uint32_t i;
  /* births inside the tile (after the migrant): best tested parent by income EMA (age >= 1, e >= THETA) fills the lowest free slot */
  {
    uint32_t c = 0;
    for (;;) {
      uint32_t f = bdvp8_lowest_free(T->alive), p = BDVP8_SLOTS, best = 0;
      if (f == BDVP8_SLOTS) break;
      for (i = 0; i < BDVP8_SLOTS; i++)
        if (((T->alive >> i) & 1u) && T->age[i] >= 1u && T->energy[i] >= cf->THETA && T->ema_slow[i] + 1u > best) { best = T->ema_slow[i] + 1u; p = i; }
      if (p == BDVP8_SLOTS) break;
      T->energy[p] -= cf->E_CHILD + cf->TAX; T->reservoir += cf->TAX;
      for (i = 0; i < BDVP8_CODONS; i++) T->genome[f][i] = T->genome[p][i];
      if (lut) lut[f] = lut[p];
      {
        uint32_t r = bdvp8_rng(cf->seed, gen, tile, f, P_REC, c);
        if ((r & ((1u << cf->REC_LOG2) - 1u)) == 0u) {               /* take receiver bank from a mate */
          uint32_t cand = ((r >> 8) & 0xFFFFu) * BDVP8_SLOTS >> 16, tries;
          for (tries = 0; tries < BDVP8_SLOTS; tries++) {
            uint32_t s = cand + tries; if (s >= BDVP8_SLOTS) s -= BDVP8_SLOTS;
            if (s != p && ((T->alive >> s) & 1u)) {
              for (i = 0; i < BDVP8_BANK; i++) T->genome[f][BDVP8_BANK + i] = T->genome[s][BDVP8_BANK + i];
              if (lut) { uint32_t z; for (z = 0; z < 256u; z++) lut[f].D[z] = lut[s].D[z]; }
              break;
            }
          }
        }
      }
      if (lut) {   /* lookup mutation: same 0/1/2 count distribution, entries redrawn */
        uint32_t r = bdvp8_rng(cf->seed, gen, tile, f, P_MUT, 100u + c);
        uint32_t nm = ((r & 7u) < 4u) ? 0u : (((r & 7u) == 7u) ? 2u : 1u), z;
        for (z = 0; z < nm; z++) {
          uint32_t q = bdvp8_rng(cf->seed, gen, tile, f, P_MUT, 200u + c * 4u + z);
          uint32_t idx = (q & 0xFFFFu) * 272u >> 16;
          if (idx < 16u) lut[f].S[idx] = (uint8_t)((q >> 16) & 15u); else lut[f].D[idx - 16u] = (uint8_t)((q >> 16) & 15u);
        }
      } else bdvp8_mutate(&T->genome[f][0], cf->seed, gen, tile, f, c * 8u);
      T->energy[f] = cf->E_CHILD; T->age[f] = 0; T->ema_fast[f] = 0; T->ema_slow[f] = 0; T->income[f] = 0;
      T->shadow_valid[f] = 0; T->alive |= 1u << f; T->births++; c++;
    }
  }
}

/* donor of tile for the exchange at generation gen: ring offset +-2^((gen>>1)&3) inside the island */
static inline uint32_t bdvp8_donor_tile(uint32_t tile, uint32_t gen) {
  uint32_t isl_base = 0, local = tile, off = 1u << ((gen >> 1) & 3u), d;
  while (local >= BDVP8_ISLAND_TILES) { local -= BDVP8_ISLAND_TILES; isl_base += BDVP8_ISLAND_TILES; }
  if (gen & 1u) { d = local + off; if (d >= BDVP8_ISLAND_TILES) d -= BDVP8_ISLAND_TILES; }
  else          { d = local + BDVP8_ISLAND_TILES - off; if (d >= BDVP8_ISLAND_TILES) d -= BDVP8_ISLAND_TILES; }
  return isl_base + d;
}

/* phase B: local births first, then the donor's migrant takes a still-free slot (else its escrow is banked) */
static inline void bdvp8_tile_phaseB(const bdvp8_cfg *cf, bdvp8_tile *T, const bdvp8_offer *in,
                                     bdvp8_lut *lut /* CPU-only, may be 0 */, const bdvp8_lut *in_lut,
                                     uint32_t gen, uint32_t tile) {
  uint32_t i, f;
  if (cf->frozen) return;
  bdvp8_tile_births(cf, T, lut, gen, tile);           /* 1. local births (tested parents) fill free slots */
  if (in->valid) {                                    /* 2. migrant takes a slot that is still free, else
                                                            its escrow is banked in this tile's reservoir  */
    f = bdvp8_lowest_free(T->alive);
    if (f == BDVP8_SLOTS) { T->reservoir += in->energy; T->escrow_returned++; }
    else {
      for (i = 0; i < BDVP8_CODONS; i++) T->genome[f][i] = in->genome[i];
      if (lut && in_lut) lut[f] = *in_lut;
      T->energy[f] = in->energy; T->age[f] = 0; T->ema_fast[f] = 0; T->ema_slow[f] = 0; T->income[f] = 0;
      T->shadow_valid[f] = 0; T->alive |= 1u << f; T->mig_in++;
    }
  }
}

/* initial tile: random genomes (zero pre-wiring), all slots alive with E0 */
static inline void bdvp8_tile_init(const bdvp8_cfg *cf, bdvp8_tile *T, uint32_t tile) {
  uint32_t i, c;
  for (i = 0; i < BDVP8_SLOTS; i++) {
    for (c = 0; c < BDVP8_CODONS; c++) T->genome[i][c] = (uint16_t)(bdvp8_rng(cf->seed, 0xFFFFFFFFu, tile, i, P_INIT, c) & 0xFFFFu);
    T->energy[i] = cf->E0; T->age[i] = 0; T->ema_fast[i] = 0; T->ema_slow[i] = 0; T->income[i] = 0;
    T->shadow_valid[i] = 0; T->shadow_off[i] = 0; T->shadow_inc[i] = 0;
    for (c = 0; c < BDVP8_MEME_CODONS; c++) T->shadow[i][c] = 0;
  }
  T->alive = (1u << BDVP8_SLOTS) - 1u; T->reservoir = cf->R0;
  T->births = T->starved = T->hazard_deaths = T->mig_in = T->meme_up = T->meme_revert = T->escrow_returned = 0;
}

/* ---------------- FNV-1a 64 state digest over canonical 32-bit words (host side) --------------- */
static inline uint64_t bdvp8_fnv_u32(uint64_t h, uint32_t v) {
  uint32_t b; for (b = 0; b < 4u; b++) { h ^= (v >> (8u * b)) & 0xFFu; h *= 0x100000001B3ull; } return h;
}
static inline uint64_t bdvp8_digest_tile(uint64_t h, const bdvp8_tile *T) {
  uint32_t i, c;
  for (i = 0; i < BDVP8_SLOTS; i++) {
    for (c = 0; c < BDVP8_CODONS; c++) h = bdvp8_fnv_u32(h, T->genome[i][c]);
    h = bdvp8_fnv_u32(h, T->energy[i]); h = bdvp8_fnv_u32(h, T->age[i]);
    h = bdvp8_fnv_u32(h, T->ema_fast[i]); h = bdvp8_fnv_u32(h, T->ema_slow[i]); h = bdvp8_fnv_u32(h, T->income[i]);
    h = bdvp8_fnv_u32(h, T->shadow_valid[i]); h = bdvp8_fnv_u32(h, T->shadow_off[i]); h = bdvp8_fnv_u32(h, T->shadow_inc[i]);
    for (c = 0; c < BDVP8_MEME_CODONS; c++) h = bdvp8_fnv_u32(h, T->shadow[i][c]);
  }
  h = bdvp8_fnv_u32(h, T->alive); h = bdvp8_fnv_u32(h, T->reservoir);
  h = bdvp8_fnv_u32(h, T->births); h = bdvp8_fnv_u32(h, T->starved); h = bdvp8_fnv_u32(h, T->hazard_deaths);
  h = bdvp8_fnv_u32(h, T->mig_in); h = bdvp8_fnv_u32(h, T->meme_up); h = bdvp8_fnv_u32(h, T->meme_revert);
  h = bdvp8_fnv_u32(h, T->escrow_returned);
  return h;
}
#define BDVP8_FNV_OFFSET 0xCBF29CE484222325ull

#endif /* BDVP8_C2_SPEC_H */
