# Stage-2 Pre-Registration — Wave-4 Squad W4-A1 (`v3_spatial`: GC-C2 Spatial Ring + Syntactic DCE Stitch Confirmation)

- **Squad:** `W4-A1` (CPU-only, `nice -n 10`, `OMP_NUM_THREADS=2`)
- **Date (UTC):** `2026-12-06`
- **Relation to Stage-1 Pre-Registration:** Stage-1 (`preregistration_w4a1.md`, SHA-256 `5985830bd1289d52bf73bc4484a8d24941ccb7e85535bee175f56480919ce5dd`) ran `v1` and its single pre-registered pivot `v2` on seeds `20261206..20261210` (both preserved untouched in `raw_runs_w4a1_v1.json` and `raw_runs_w4a1_v2.json`).
- **Stage-1 Forensic Diagnosis:**
  1. In `v2`, whenever `arm3_thronglet_stitch` discovered the latent blocks of a held-out task (`B0, B1, B3`), it solved **100%** of those brand-new unseen tasks to exact **`64/64 = 100.0%`** on sealed inputs (`H0 = 1.00`, `H3 = 1.00`, 9-op diamond `H8 = 1.00` vs `~10%` in Arms 0–2).
  2. However, panmictic 152-tile global tournament selection collapsed island diversity in `~3.6` generations across **all 4 arms**, stalling Tier-1 discovery at `~2.5/6` blocks (so `v2` pooled delta was `+7.6 pp [-3.9, +19.1]`), and dead unreferenced codons reading `r2` inside mastered elites occasionally raised `n_in = 3` and hid valid 3-codon sub-circuits from Stitch.
- **Stage-2 Confirmatory Protocol (Locked BEFORE compilation/execution):**
  1. **Hardware-Faithful GC-C2 Spatial Ring Selection (identical across ALL 4 arms):** Replace panmictic island-wide tournament with 1D spatial ring neighborhood selection (`radius ±4` tiles inside each `152`-tile island, zero division, branch-only wrap; Arm 2 Kirby tutors drawn from local `±8` ring).
  2. **Syntactic Dead-Code Elimination (DCE) inside Stitch Sleep (`0` oracle calls):** Strip unreferenced dead codons (pure backward liveness from `r[0]`) from mastered frontier elite copies (`last_exact >= 48/64`) before `2–4` codon Stitch anti-unification.
  3. **Horizon:** `G_TRAIN = 600` (`SLEEP_PERIOD = 50`, Sleep at `50..550`), `G_ADAPT = 250` (strictly matched integer evaluation budgets across all 4 arms!).
  4. **Zero-Overfitting Fresh Confirmatory Cohort:** Evaluate on **10 seeds total**:
     - `5` original seeds (`20261206..20261210`) +
     - **`5` brand-new untouched confirmatory seeds (`20261211..20261215`)**,
     - plus `3` fresh Label-Shuffle null control seeds (`20261211..20261213`).
- **Pre-Registered Confirmatory Pass Bars:**
  1. On the **5 fresh untouched confirmatory seeds (`20261211..20261215`)** AND the **10-seed pooled cohort**: Arm 3 (`arm3_thronglet_stitch`) beats **each** of Arms 0, 1, and 2 on Cold-Start Pure-Library Transfer AND Warm-Start Colony Transfer by **`>= +15.0 pp`** with 95% paired Student-t CI strictly `> 0` (`5/5` fresh seeds positive!).
  2. `max_tile_drift == 0`, `max_global_drift == 0`, `verify_rewrite_diffs == 0`, exact evaluation budget parity, `sizeof(ColonyLibrary) == 512 B <= 1 KiB`, and fresh Label-Shuffle null `< 12.0%`.
  3. If passed, trigger independent read-only Codex Sol (`gpt-6.1-sol`, `high`) audit (`AUDIT_SOL_W4A1.md`).
