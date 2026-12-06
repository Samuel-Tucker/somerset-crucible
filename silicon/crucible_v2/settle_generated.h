// Derived from the pinned header by split_phase.py.
static inline void settle_after_play(const bdvp8_cfg *cf, const bdvp8_world *w, bdvp8_tile *T,
                                     bdvp8_lut *lut /* [6] or 0 */, uint32_t gen, uint32_t tile,
                                     bdvp8_offer *offer_out, bdvp8_lut *offer_lut /* CPU-only, may be 0 */,
                                     bdvp8_scratch *S) {
  uint32_t i, j, n = bdvp8_popcount32(T->alive), k = bdvp8_k_at(cf, gen);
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
