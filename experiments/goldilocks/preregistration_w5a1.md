# W5-A1 Preregistration · GOLDILOCKS-V2 (Coupled Cross-Module Epistasis)

## Hypothesis and Upgrade from GOLDILOCKS-V1 (W4-M1)

In `W4-M1` (`GOLDILOCKS-V1`), the Thronglet colony (`A`) solved 3/5 circuit trees and 2/5 stateful protocols while PPO (`B1`), flat ES (`B2`), neural experts (`B3`), and random search (`C`) all finished at 0/5. However, a separable single-module coordinate sweep (`B4`) solved 5/5 in both families because every module in `GOLDILOCKS-V1` could be improved strictly independently of the other 15 modules.

`GOLDILOCKS-V2` upgrades the benchmark with **coupled cross-module epistasis, shared-bus parity, and stateful feedback** across all 16 8-bit modules (8 coupled pairs):
- **Base & Deceptive Lure Layer:** Each module `l in {0..15}` keeps a bitwise Hamming lure `lure[l]` (strict 1-bit trap worth up to 8 points) and two mutually separated chip-signature alleles (`popcount >= 4` pairwise): a true target `ref[l]` (+14 base) and a locally tempting deceptive-bus allele `dec[l]` (+18 base).
- **Coupled Pair Epistasis & Shared-Bus Parity (`Tree`) / Stateful Handshake Carry (`Protocol`):** Each coupled pair `(2p, 2p+1)` combines the two 32-step 3-bit chip signatures (`XOR` shared-bus parity for `Tree`; 1-bit rotated feedback carry `rotl(sig[2p], 1) XOR sig[2p+1]` for `Protocol`).
  - True coupled pair `(T, T)` matching `bus_true[p]`: `+32` synergy bonus (pair total `14 + 14 + 32 = 60`).
  - Deceptive coupled pair `(D, D)` matching `bus_dec[p]`: `+10` lock-in bonus (pair total `18 + 18 + 10 = 46`).
  - Cross-polarity bus clash `(T, D)` or `(D, T)`: `-20` clash penalty (pair total `14 + 18 - 20 = 12 < 14`).
- **Higher-Order Cross-Block Hierarchy:** Complete true subtrees of spans 4, 8, 16 (`Tree`, 7 internal nodes) or consecutive authenticated frame prefixes 2..8 (`Protocol`, 7 links) award `+20` each (max `+140`; global optimum `full = 620`). Deceptive hierarchy awards `+2` (`Tree`, trap score `382`) or `+1` (`Protocol`, trap score `375`).
- **Proven Mathematical Properties (checked by `./goldilocks_v2 self-test`):**
  1. `lures` is a strict 1-bit local optimum (`128` vs `127` across all 128 1-bit neighbours).
  2. `dec_genome` is a **strict 1-module local optimum across all 4,080 single-module neighbours** (`score(nb) < score(dec_genome)` for every locus and every other allele), breaking greedy separable single-module sweeps.
  3. Every span-2 `(D, D) -> (T, T)` modular crossover from `dec_genome` strictly increases the score (`+8` in `Tree`, `+7` in `Protocol`), preserving genuine modular stepping-stone structure for speciated crossover and `Meme64`.
  4. Held-out audits test ONLY the true target `ref[0..15]` across 4,096 unseen local checks (512 strata × 8 palette inputs) plus 256 unseen full-genome nonlinear GF(8) / stateful-protocol composition checks.

## Design, Cohort, and Dual Showdowns

- **Host & Execution Constraints:** CPU-only execution, compiled C++17 (`g++ -std=c++17 -O3 -march=native -Wall -Wextra -Wpedantic`), `nice -n 10`, `OMP_NUM_THREADS=2`, single serial process at a time.
- **Paired Held-Out Cohort:** **10 fresh paired seeds** (`>= 5` required), each generating one `tree` and one `protocol` instance from OS entropy (`secrets.randbits(64)`) strictly AFTER this manifest and all sources/binaries are SHA-256 sealed. Within each `(family, seed_index)`, every arm receives the exact same fixture file and solver seed.
- **Zero-Leak Contract:** Solver arms receive ONLY the scalar callable `verifier.score(genome) -> int`. No reference alleles, deceptive alleles, lures, target seeds, module masks, audit labels, or work counters enter any solver.
- **Showdown 1 — Equal Evaluation Budget:** Exactly `Q = 245,760` whole-candidate scalar verifier calls per cell (including init, repeats, and post-solve calls), across all 6 arms × 2 families × 10 seeds (`120` true cells + `120` shuffled cells = `240` cells).
- **Showdown 2 — Equal Wall-Clock Budget:** Exactly `T = 150.0 ms` wall-clock budget per cell (checked every 64 evaluations so warp fill is exact `0` and clock overhead is uniform), across all 6 arms × 2 families × 10 seeds (`120` true cells on the same held-out fixtures). Both actual elapsed wall-clock seconds and completed evaluations are reported.
- **Development Exclusion:** Fixed development seeds `700001–700006` (3 instances per family) were used solely to verify the engine, calibrate PPO learning rate (`{0.002, 0.006, 0.016}`), and finalize the 24-island allopatric speciation ecology. Development data (`DEV_W5A1.json`) are excluded from confirmatory statistics.

## Registered 6 Arms

- **Arm A (Thronglet Island Colony):** 14,592 logical worker slots across 24 islands (12 odd allopatric explorer islands that explore locally in isolation and re-speciate upon 1,500 stagnant cycles; 12 even integrator islands that preserve and recombine surprise-gated 64-byte `Meme64` sub-blocks via aligned modular crossover), plus exact ATP op-cost conservation (`income=4`, `action 6=3`, `action 7/8=4`, `Meme64 import=8`, `Meme64 write=4`, `fallback=2`; zero drift asserted every cell).
- **Arm B1 (Tuned Neural RL — PPO):** 8→12 neural actor/critic over all 9 proposal actions (including modular substitution and aligned sub-block crossover), clipped surrogate objective (`±0.2`), 128-step rollout batches, 3 epochs, entropy bonus, value baseline; learning rate selected on dev seeds from `{0.002, 0.006, 0.016}`.
- **Arm B2 (Flat ES / Single-Population Mutation):** 32-member single population, tournament selection, heavy-tailed bit mutations, uniform bit crossover, periodic restarts.
- **Arm B3 (Neural Expert Bank):** 3 online contextual-bandit neural experts over all 9 proposal actions, gated by progress/stagnation, trained strictly on counted scalar scores.
- **Arm B4 (Structure-Aware Separable Module Sweep — Rival to Beat):** Exact coordinate ascent over the 16 public modules in fresh randomised locus order, evaluating all 255 alternative alleles per locus and moving to the true coordinate argmax, with automatic random restart from a fresh random genome whenever a full 16-module sweep yields zero improvement (strictly stronger than `W4-M1` B4 on local optima).
- **Arm C (Random Search):** Uniform independent random genomes.

## Hard-Fail Leak Gate & Confirmatory Pass Criteria

1. **Pre-Run Self-Test:** `./goldilocks_v2 self-test` must pass before sealing and before opening held-out seeds.
2. **Hard-Fail Label-Shuffle Gate (runs BEFORE any true-label held-out fixture is created):** All `120` shuffled cells (`10 seeds × 2 families × 6 arms`, `Q = 245,760`) run first with independent `train_shuffle` and `audit_shuffle` seeds across 512 independent `S_8` palette strata (`4,096` checks, exact chance `512/4,096 = 12.5%`). Exact `S_8` fixed-point Chernoff bound (`slope = 0.18`, Bonferroni FWER `<= 0.01` across 120 cells) defines the hard rejection cutoff. An injected-oracle negative control test must reject a perfect audit (`exit 42`, zero true fixtures created) and accept chance. If ANY real shuffled cell reaches the cutoff, record `BLOCKED_LEAK`, exit `42`, and withhold all true-label results.
3. **Exact Solve Definition:** Maximum scalar score (`620/620`) AND `4,096/4,096` unseen local audit checks (with `256/256` unseen nonlinear composition audit checks reported separately).
4. **Statistical Tests (`n = 10` pairs, `df = 9`):** Two-sided 95% paired Student-t intervals (`t_{0.975, 9} = 2.262157`) and exact two-sided paired sign-flip randomization p-values (`2^10 = 1,024` flips, min `p = 0.001953`) for `A minus control` against each of `B1, B2, B3, B4, C` and against the per-seed maximum of all five rivals (`max_all_5`), plus exact two-sided Clopper-Pearson 95% CIs on marginal solve rates.
5. **PASS Gate (triggers independent read-only Codex Sol audit `AUDIT_SOL_W5A1.md`):**
   - Shuffle gate passes `120/120`, ATP drift is `0` across all cells, and full deterministic replay matches `240/240` equal-eval cells bit-for-bit.
   - In BOTH `tree` and `protocol`, and in BOTH Equal-Evaluation AND Equal-Wall-Clock showdowns, Arm `A` beats ALL FIVE rivals (`B1, B2, B3, B4, C`, and `max_all_5`) on exact unseen solves, scalar score, and held-out audit accuracy with **95% paired CI lower bound > 0**!
