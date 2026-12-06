# Audit receipts

These summaries cover the archived independent Sol reviews and the kept evidence. Replay commands run local checks on the released material.

## C2 Silicon Engine

- **Rung 1.** Corrected dual-bank physical run, 1,200 generations, 14,592 organisms and 560,332,800 ticks. All 284,544 final state words matched the CPU. A tick is one organism taking part in a trial. [Physical summary](../silicon/rung1/physical.json)
- **Crucible v2.** The independent review upheld all 19 physical snapshots and zero drift. The 408,576 words in each snapshot matched the frozen CPU reference. Its counted live-participant tick definition and workload differ from Rung 1. [Per-case receipt](../silicon/crucible_v2/physical.json)
- **W4-M3.** The later Sol PASS covered the scope-matched comparison that the earlier review found missing. One physical measurement was 0.644066 s. Ten single-thread runs gave a median of 16.871984 s and a 26.196× ratio, with a CPU-side interval of 21.271–28.792×. The fastest measured CPU arm in the follow-up gave 22.747×. [Timing samples](../sol_locks/data/w4m3_cv2_silicon.json)
- **S5.** Sol passed offline K1, K2, K3 and the optional migration build at zero division symbols and 35,392 B/tile. K1 compared 31,810,560 words. K2 and K3 each compared 12,724,224. All matched the independent CPU model. Physical throughput was unmeasured for these builds. [Offline receipt](../silicon/s5/result.json)

## World-Smith C

W4-M3 Sol PASS. The 500 relabellings covered five seeds, five disguise families and all 12 curriculum rungs. The certificate gate rejected 60 corrupted metadata certificates, 60 target substitutions and 60 forged scores. The audit verified all 385,024 witness decisions and reconciled 1,920 episodes and 7,840 blocks with zero reported chain or reward drift. The release reruns the qualification design on the portable implementation. [Upstream receipt](../sol_locks/data/w4m3_s2_worldsmith.json)

## Compositional transfer

W5-C2 Sol PASS on all five gates. The independent audit reconciled all 12 seeds. Across three arms that is 36 CPU ledgers, each checking energy 100,000 times. G5 also retained the physical zero-drift qualification, a separate check on a different workload. The held-out panel covered depths five to eight. Full-arm whole-map accuracy was 0% at 1k and 10k, 8.33% at 50k and 100% at 100k. The strongest registered naive baseline was 0.708% exact byte. A grammar-aware analyst recovered the library in 96 training queries. The converged population supports a claim about learning and composing a fixed family. [Evidence registration](../sol_locks/data/w5c2_registered.json) · [Re-score inputs](../sol_locks/data/w5c2_replay/)

## Goldilocks

Third-lock Sol PASS, seven preregistered gates. All six arms saw paired circuit-tree and stateful-protocol fixtures. An exact solve required 620/620 objective points and 4,096/4,096 independent local audit cases. Recorded stopwatch cells ran 148.000000–148.072125 ms. The 120 real shuffle controls cleared the fixed cutoff of 614, and the isolated injection failed as expected with exit 42. Sol reconciled the deterministic fields across 40 fixture replays and 240 equal-query cells. [Preregistration](../experiments/goldilocks/preregistration_w6_goldilocks.md) · [Result](../experiments/goldilocks/result.json) · [Replay receipt](../experiments/goldilocks/REPLAY_AUDIT_W6_GOLDILOCKS.json)

## Thronglet-Stitch

Second-lock Sol PASS, seven gates. Five fresh seeds covered seven arms plus three shuffle-control cells. All 38 ROMs were 512 bytes and froze before held-out tasks were constructed. Cold sealed accuracy improved by 25.02–26.60 pp over the six rivals. Pooled causal compression was 170 causal operations per 53 causal codons across 20 qualifying cold winners. The 34,507,625 equivalence checks each covered the 4,096-input domain and found zero output-bit differences. Sol also checked six named ARM64 routines for division instructions. The C2-ready footprint is an ABI sizing result. Physical Stitch execution remains unmeasured. [Preregistration](../experiments/stitch/preregistration_w6_stitch.md) · [Result](../experiments/stitch/result.json) · [Cell and ROM receipts](../experiments/stitch/cells/)
