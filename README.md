# Somerset Crucible

Small, reproducible experiments in discrete evolutionary search. The open core contains an integer colony simulator, World-Smith benchmark generation, budget and conservation checks, and a callable organ with four-valued logic. The campaign receipts cover both useful results and failed hypotheses.

## Replay locally

Use Python 3.10+, Make and a compiler with C++20 support (Clang or GCC). The core and most experiments use C++17. No Python packages, accelerator or network connection are needed for the default replay.

```sh
make test
```

This verifies SHA-256, builds and checks the CPU reference, re-scores the 100,000-generation traces, runs a fresh 500-disguise World-Smith campaign, checks retained Goldilocks and Stitch receipts, and reruns the native sidetrack and toy diffusion tests. It regenerates all 40 Goldilocks fixtures and reruns four solver cells by default. The test receipt goes in `build/latest_test_receipt.json`.

## What works

| Experiment | Result | Evidence and scope |
|---|---|---|
| C2 Silicon Engine | [Measured] Rung 1 dual-bank ran at **2.248 billion organism-ticks/s** across **14,592** organisms. Crucible v2 matched **7,762,944/7,762,944** state words. W4-M3 recorded **26.20×** versus the optimised single-thread CPU and **22.75×** versus the fastest measured CPU arm. S5 compiled at **35,392 B/tile** (35.4 kB or 34.56 KiB), with **`DIV_SYMS = 0`**. | Physical Rung 1 and v2 receipts, scope-matched W4-M3 timing, and an offline S5 build and model audit. The timing ratio uses one physical observation. [Silicon evidence](receipts/AUDIT_SUMMARY.md#c2-silicon-engine) |
| World-Smith C | [Measured] **500/500** adversarial relabellings rejected at **0.0** novelty. **385,024/385,024** certificate decisions verified, and **180/180** invalid certificates rejected. | S2 as qualified in W4-M3. The package rechecks the upstream receipt and runs a fresh campaign. [World-Smith evidence](receipts/AUDIT_SUMMARY.md#world-smith-c) |
| Transfer at 100,000 generations | [Measured] W5-C2 passed **5/5** gates, reached **100.00%** exact whole-function transfer and recorded **37/37** zero-drift ledger records across 36 CPU seed–arm ledgers and one separate physical qualification. Earlier S4 reported **0.415%** exact unseen accuracy. W4-M2 later reached **83.34%** exact whole-function transfer. | The three results used different protocols. W5-C2 composes within a fixed affine family. [Transfer evidence](receipts/AUDIT_SUMMARY.md#compositional-transfer) |
| Goldilocks coupled traps | [Measured] **38/40** exact solves versus **0/40 per rival**, across five rivals, two families and two budgets. Equal-query cells used **245,760** calls each. The timed search used a **148 ms** cooperative deadline. ATP drift was **0**. [Derived] **72/72** registered paired interval lower bounds were positive, with a minimum of **+27.507 pp**. | Third lock, **7/7** Sol gates. [Goldilocks evidence](receipts/AUDIT_SUMMARY.md#goldilocks) |
| Thronglet-Stitch sleep library | [Measured] **512 B** ROM per cell, **34,507,625/34,507,625** exhaustive rewrite checks with zero bit differences, and **0** ATP drift. [Derived] **3.21×** pooled causal compression and **+25.0 to +26.6 pp** cold sealed accuracy over six rivals. | Second lock, **7/7** Sol gates. The ROM and rewrite evidence are replayable from retained cells. [Stitch evidence](receipts/AUDIT_SUMMARY.md#thronglet-stitch) |

## What failed

- **Landscape dependence.** At 20,000 queries, the best Thronglet arm led by **+80 pp** on block-deceptive traps and trailed by **−60 pp** on smooth Royal Road.
- **Neural imitation.** S9 recorded zero exact held-out solves across its five primary arms in both arenas. Its extra raw-colony arm also scored zero. The colony-to-neural pipeline failed its preregistered comparison.
- **SAT and circuits.** In a 20-case exploratory sidetrack, Goldilocks scored **16/20**. Both Qwen 4 arms scored **0/20** under the original parser and budgets. The simple hill-climber scored **17/20**. The separate toy SPN reached the 45–55% flip band for **256/256** bit pairs by round four.

[Failure map](HONEST_KILLS.md) · [Hash and archive provenance](receipts/PROVENANCE.md) · [Replay scope and additional commands](REPLAY.md)

## Licence

MIT. See [LICENSE](LICENSE).
