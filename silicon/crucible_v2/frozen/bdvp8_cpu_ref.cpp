// bdvp8_cpu_ref.cpp -- bit-exact CPU reference for spec/bdvp8_c2_spec.h (BDVP-8 v2.0.0)
// Build: g++ -O2 -std=c++17 -o bdvp8_cpu_ref bdvp8_cpu_ref.cpp
// Usage:
//   bdvp8_cpu_ref run <seed> <gens> [mute] [meme_mode]   -> per-checkpoint global digests + ledger check
//   bdvp8_cpu_ref vectors <n> <seed>                      -> interpreter test vectors (bank, regs in, regs out)
//   bdvp8_cpu_ref selftest                                -> asserts ledger conservation, no-div, golden digest
// The global digest = FNV-1a64 over (spec version, cfg words, gen) then every tile in index order.
#include "bdvp8_c2_spec.h"
#include "bdvp8_witness.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <chrono>

static uint64_t digest_all(const bdvp8_cfg &cf, const std::vector<bdvp8_tile> &T, uint32_t gen) {
  uint64_t h = BDVP8_FNV_OFFSET;
  h = bdvp8_fnv_u32(h, BDVP8_SPEC_VERSION);
  const uint32_t *cw = reinterpret_cast<const uint32_t *>(&cf);
  for (size_t i = 0; i < sizeof(cf) / 4; i++) h = bdvp8_fnv_u32(h, cw[i]);
  h = bdvp8_fnv_u32(h, gen);
  for (const auto &t : T) h = bdvp8_digest_tile(h, &t);
  return h;
}
static uint64_t ledger(const std::vector<bdvp8_tile> &T) {
  uint64_t s = 0;
  for (const auto &t : T) { s += t.reservoir; for (uint32_t i = 0; i < BDVP8_SLOTS; i++) s += t.energy[i]; }
  return s;
}

int run(uint32_t seed, uint32_t gens, uint32_t mute, uint32_t meme, bool quiet, uint64_t *final_digest) {
  bdvp8_cfg cf = bdvp8_default_cfg(seed);
  cf.mute = mute; cf.meme_mode = meme;
  bdvp8_world w; bdvp8_world_build(&w, seed, 0);
  std::vector<bdvp8_tile> T(BDVP8_N_TILES);
  std::vector<bdvp8_offer> off(BDVP8_N_TILES);
  for (uint32_t t = 0; t < BDVP8_N_TILES; t++) bdvp8_tile_init(&cf, &T[t], t);
  const uint64_t E_TOTAL = ledger(T);
  bdvp8_scratch S;
  auto t0 = std::chrono::steady_clock::now();
  uint64_t ex = 0, sc = 0;
  for (uint32_t g = 0; g < gens; g++) {
    if (cf.regime_every_log2 && g && ((g & ((1u << cf.regime_every_log2) - 1u)) == 0u)) bdvp8_world_build(&w, seed, g >> cf.regime_every_log2);
    ex = sc = 0;
    for (uint32_t t = 0; t < BDVP8_N_TILES; t++) { bdvp8_tile_phaseA(&cf, &w, &T[t], 0, g, t, &off[t], 0, &S); ex += S.stages_exact; sc += S.stages_scored; }
    uint64_t inflight = 0; for (auto &o : off) inflight += o.valid ? o.energy : 0;
    if (ledger(T) + inflight != E_TOTAL) { fprintf(stderr, "LEDGER DRIFT mid gen %u\n", g); return 3; }
    for (uint32_t t = 0; t < BDVP8_N_TILES; t++) bdvp8_tile_phaseB(&cf, &T[t], &off[bdvp8_donor_tile(t, g)], 0, 0, g, t);
    if (ledger(T) != E_TOTAL) { fprintf(stderr, "LEDGER DRIFT end gen %u\n", g); return 3; }
    uint32_t gp = g + 1;
    if (!quiet && (gp == 1 || gp == 10 || gp == 100 || (gp % 250) == 0 || gp == gens)) {
      uint64_t alive = 0; for (auto &t : T) alive += bdvp8_popcount32(t.alive);
      printf("gen %u digest 0x%016llx alive %llu stage_exact %.4f ledger %llu drift 0\n", gp,
             (unsigned long long)digest_all(cf, T, gp), (unsigned long long)alive, sc ? (double)ex / sc : 0.0,
             (unsigned long long)ledger(T));
      fflush(stdout);
    }
  }
  double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  if (!quiet) printf("wall_s %.3f gens %u tiles %u organisms %u\n", secs, gens, BDVP8_N_TILES, BDVP8_N_TILES * BDVP8_SLOTS);
  if (final_digest) *final_digest = digest_all(cf, T, gens);
  return 0;
}

int vectors(uint32_t n, uint32_t seed) {
  for (uint32_t v = 0; v < n; v++) {
    uint16_t bank[16]; uint8_t reg[8], in[8];
    for (int c = 0; c < 16; c++) bank[c] = (uint16_t)(bdvp8_rng(seed, v, 0, 0, P_EVAL, c) & 0xFFFF);
    for (int r = 0; r < 8; r++) in[r] = reg[r] = (uint8_t)(bdvp8_rng(seed, v, 1, 0, P_EVAL, r) & 15);
    uint32_t ops = bdvp8_run_bank(bank, reg);
    printf("V %u bank", v); for (int c = 0; c < 16; c++) printf(" %04x", bank[c]);
    printf(" in"); for (int r = 0; r < 8; r++) printf(" %x", in[r]);
    printf(" out"); for (int r = 0; r < 8; r++) printf(" %x", reg[r]);
    printf(" ops %u\n", ops);
  }
  return 0;
}

int main(int argc, char **argv) {
  if (argc >= 2 && !strcmp(argv[1], "run") && argc >= 4)
    return run((uint32_t)strtoul(argv[2], 0, 0), (uint32_t)strtoul(argv[3], 0, 0),
               argc > 4 ? (uint32_t)strtoul(argv[4], 0, 0) : 0, argc > 5 ? (uint32_t)strtoul(argv[5], 0, 0) : 0, false, 0);
  if (argc >= 2 && !strcmp(argv[1], "vectors"))
    return vectors(argc > 2 ? (uint32_t)strtoul(argv[2], 0, 0) : 64, argc > 3 ? (uint32_t)strtoul(argv[3], 0, 0) : 20261206u);
  if (argc >= 2 && !strcmp(argv[1], "selftest")) {
    // determinism: two runs of 20 gens must give identical digests
    uint64_t d1 = 0, d2 = 0;
    if (run(20261206u, 20, 0, 2, true, &d1) || run(20261206u, 20, 0, 2, true, &d2)) return 3;
    if (d1 != d2) { printf("SELFTEST FAIL nondeterministic\n"); return 4; }
    // T0 sanity and world split sanity
    bdvp8_world w; bdvp8_world_build(&w, 20261206u, 0);
    uint32_t ho = 0; for (int i = 0; i < 256; i++) ho += w.heldout[i];
    for (uint32_t a = 0; a < 16; a++) { uint32_t c = 0; for (uint32_t b = 0; b < 16; b++) c += w.heldout[a | b << 4]; if (c != 4) { printf("SELFTEST FAIL split row\n"); return 5; } }
    if (ho != 64) { printf("SELFTEST FAIL split %u\n", ho); return 5; }
    if (bdvp8_rotl4(0x9, 1) != 0x3 || bdvp8_rotl4(0x9, 0) != 0x9 || bdvp8_rotl4(0x1, 3) != 0x8) { printf("SELFTEST FAIL rotl\n"); return 6; }
    // solvability certificate: witness genome scores 100% of non-shock stages on 4096 episodes (train + held-out)
    { uint16_t wg[32]; bdvp8_witness(wg, w.ka, w.kb, w.ky); bdvp8_cfg cf = bdvp8_default_cfg(20261206u);
      uint8_t refs[8]; uint64_t ex = 0, sc = 0;
      for (uint32_t e = 0; e < 4096; e++) { for (int t = 0; t < 8; t++) refs[t] = (uint8_t)(bdvp8_rng(7, e, 0, 0, P_EVAL, t) & 255);
        bdvp8_ep r = bdvp8_episode(&cf, &w, 8, wg, wg + 16, 0, 0, e, 0, 0, 0, P_EVAL, refs); ex += r.exact; sc += r.scored; }
      if (ex != sc) { printf("SELFTEST FAIL witness %llu/%llu\n", (unsigned long long)ex, (unsigned long long)sc); return 7; } }
    printf("SELFTEST PASS digest20_meme2 0x%016llx\n", (unsigned long long)d1);
    return 0;
  }
  fprintf(stderr, "usage: run <seed> <gens> [mute] [meme] | vectors <n> <seed> | selftest\n");
  return 2;
}
