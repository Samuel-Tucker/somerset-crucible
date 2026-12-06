/* bdvp8_witness.h -- constructive solvability certificate for any BDVP-8 world (ka, kb, ky).
 * Sender (1 op):   r0 = r1 ^ ka                      -> m = a' (gauge-removed cue)
 * Receiver (8 ops): r6 = r2 ^ kb ; r0 = rotl(r1,1) ; r0 ^= r1 & r6 ; r0 ^= ky ;
 *                   r5 = r7 & 1 ; r0 ^= r5 ; r7 = r1 & r3 ; r0 &= r3
 * Remaining codons are NOP.  Verified exhaustively by the CPU reference (spec/bdvp8_cpu_ref selftest). */
#ifndef BDVP8_WITNESS_H
#define BDVP8_WITNESS_H
#include "bdvp8_c2_spec.h"
static inline uint16_t bdvp8_codon(uint32_t op, uint32_t d, uint32_t s1, uint32_t s2, uint32_t imm3) {
  return (uint16_t)(op | (d << 4) | (s1 << 7) | (s2 << 10) | (imm3 << 13));
}
static inline uint16_t bdvp8_codon_imm4(uint32_t op, uint32_t d, uint32_t s1, uint32_t imm4) {
  return bdvp8_codon(op, d, s1, (imm4 >> 3) & 1u, imm4 & 7u);
}
static inline void bdvp8_witness(uint16_t *g /*32*/, uint32_t ka, uint32_t kb, uint32_t ky) {
  uint32_t i; for (i = 0; i < 32u; i++) g[i] = OP_NOP;
  g[0] = bdvp8_codon_imm4(OP_XORI, 0, 1, ka);
  g[16] = bdvp8_codon_imm4(OP_XORI, 6, 2, kb);
  g[17] = bdvp8_codon(OP_ROTL, 0, 1, 0, 1);
  g[18] = bdvp8_codon(OP_ANDX, 0, 1, 6, 0);
  g[19] = bdvp8_codon_imm4(OP_XORI, 0, 0, ky);
  g[20] = bdvp8_codon_imm4(OP_ANDI, 5, 7, 1);
  g[21] = bdvp8_codon(OP_XOR, 0, 0, 5, 0);
  g[22] = bdvp8_codon(OP_AND, 7, 1, 3, 0);
  g[23] = bdvp8_codon(OP_AND, 0, 0, 3, 0);
}
#endif
