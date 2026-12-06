# Replay

Run `make test` from the root. It compiles with your local toolchain and writes temporary artefacts under `build/`. All assertions use normal Python and compiler settings with assertions enabled. To run just the W5-C2, W4-M3 and World-Smith checks, use `make sol-locks`.

## Campaigns

| Campaign | What the default replay checks | Additional replay |
|---|---|---|
| Silicon | C2 reference self-test, S5 CPU directed tests, physical parity summaries and scope-matched timing arithmetic. | Original Rung 1 and v2 reference code, the CPU timing bracket, and Poplar graph and codelet sources are under `silicon/`. Hardware builds require a compatible Poplar SDK and Mk1 card. The hardware receipts describe the original runs. |
| World-Smith | 500 fresh disguises, 180 invalid certificates and the upstream seed-level tallies. | `make sol-locks` prints the detailed campaign receipt. |
| W5-C2 | Re-runs the frozen scorer on 12 training and observer traces, compares the full result numerically when platform float formatting differs, rechecks all five gates and runs a byte-tamper control. | `train.cpp`, `observe.cpp` and their headers are retained in the replay directory. The original sealed-bank key is absent. Scoring needs only the disclosed traces. |
| Goldilocks | Checks 360 retained rows, all confidence interval lower bounds, frozen seed hashes and 240 deterministic replay records. Regenerates 40 fixtures and reruns four native solver cells. | After the default build, run `python3 -B scripts/replay_native.py --full-goldilocks` to rerun all 240 equal-query solver cells. Timed conclusions come from the retained measurements. |
| Stitch | Recounts all 38 cell receipts, hashes all ROMs, and recomputes the paired effects, compression and rewrite counters. | On macOS, compile with `clang++ -std=c++17 -O3 experiments/stitch/stitch_w6.cpp -o build/stitch` and run `build/stitch self-test`. A cell takes arguments `ARM SEED true ROM JSON`. Arm 6 also takes the 11 occupancy counts from arm 3 for the same seed. Large re-runs depend on the host and are outside the default replay. |
| Negative results | Re-scores the retained SAT and circuit candidates, reruns the two native arms and exhaustive toy diffusion, and checks the W4-D1 and S9 receipt tallies. | W4-D1 source uses NumPy. S9 training source uses PyTorch. Qwen model calls and the full S9 training sweep are outside the offline replay. |

The original W6 campaign scripts are included as protocol references. Their historical locks include an exact compiled binary and campaign outputs. Use the release replay commands above to validate the source release.
