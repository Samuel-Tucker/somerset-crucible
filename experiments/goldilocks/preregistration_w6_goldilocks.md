# W6-FIX preregistration — GOLDILOCKS-V2 cleanroom
Retain W5-A1's objective, six search algorithms and PPO setting (from the sealed W5-A1 development receipt), Q=245,760, T=150 ms, 10 independent OS-entropy pairs with two families per pair, and every registered comparative threshold. Previous seeds and development targets are excluded. Each pair uses the same fixture and solver seed for all six arms. Exact solve remains 620/620 plus 4,096/4,096 local audit. The 256 composition probes are reported separately.

## G1: Freeze and chronology
On CPU only, compile with clang++ -std=c++17 -O3 -Wall -Wextra -Wpedantic, verify engine self-tests, then write PRE_RUN_SHA256SUMS and a dated receipt before drawing any injected or confirmatory seed. Verify the manifest before run, replay and final result. Retain fixtures and raw evidence including elapsed wall time. Never reuse or selectively replace confirmatory seeds or timed cells.

## G2: Metric provenance
Search work and timings are measured. Paired Student-t 95% intervals (10 pairs, df=9), sign flips, Clopper–Pearson intervals, and the 32-lane length-sorted counterfactual (packing measured histogram counts) are derived. The isolated negative control is executed, and its subprocess must exit 42 after recording a 4,096/4,096 perfect prediction with zero true held-out fixtures. Its source injects the truth at the binary audit prediction boundary only for one shuffled cell. The full independent real shuffle must pass 120/120. The threshold is the W5-A1 exact S8 fixed-point Chernoff construction with Bonferroni upper bound 0.01.

## G3: Protocol state disjointness and scalar firewall
Search receives a scalar scorer. Its input and objective are unchanged. At each protocol locus draw 32 distinct post-transition challenge states outside the union of the true-allele and deceptive-allele scoring states (32 steps of each trajectory). Persist the per-context XOR masks from the corresponding target scoring trajectory states to the new challenge states. Apply that same mask at the same transition step for every candidate during the audit. XOR-induced output recoding is bijective for each step's emitted bits. Verify audit injectivity in development and check all 512 true probe states in every confirmation fixture twice, in C++ at generation and separately from binary fixture bytes in Python. Retain exact fixture bytes and digests. Generate and score all confirmation shuffles before the first true confirmation fixture. Development reference fixtures are reconstructed from their fixed historical development seeds in their own directory.

## G4: ATP
Abort any row with differing granted ATP versus paid plus balance. Include real and injected shuffle, equal-query and timed arms in the audit.

## G5: Statistics
For both families and both budgets require A minus each named rival and the per-seed maximum of all five to have strictly positive paired 95% lower bounds for exact solve, score, and local audit accuracy. Report all contrasts and pairing checks based on fixture hashes and cohort indexes.

## G6: Equal budgets
Each equal-query row must consume exactly 245,760 scalar calls. The measured timed window includes arm initialisation, search and finalisation. Fixture I/O, common verifier table setup, and isolated post-search auditing are outside that window. All arms stop cooperatively starting at 148 ms, polling at boundaries of query pairs, for completed 32-lane traces. A 150 ms OS watchdog terminates any late search and a separate monotonic check rejects any elapsed outside [148,150] ms. PPO has no unused end-of-window fit after the final proposal. No process retry or clipping on a missed deadline. Report each actual duration and completed queries. Arm B4 must finish with zero exact solves under both regimes.

## G7: Fidelity
Run complete deterministic fixture and equal-query replay (40 fixtures and 240 cells, excluding nondeterministic timing fields). Final PASS includes all comparative, integrity and replay gates. Obtain an independent read-only Codex Sol 6.2 audit after the evidence is retained.

## Preserved first attempt
The first W6 run invalidated its entire confirmatory cohort when the two-million-query inherited safety cap stopped B4 before the required 148 ms. The independent hard stop worked and the benchmark emitted no early B4 timed row. The complete first-attempt packet remains in the sibling w6_goldilocks_attempt1 folder and is excluded from inferential results. This second lock raises the timed safety limit to 64 Mi queries and leaves the exact query budget, timer bounds, fixture design, hypotheses and statistical thresholds unchanged. A new cohort is drawn after this new seal, excluding both previous W6 seed files and W5 seeds.

## Second-attempt audit finding and third lock
The second locked attempt met the stopwatch and all statistical thresholds. During the independent audit, the reviewer identified that 16 B1 cells ended immediately after fitting a complete rollout that produced no subsequent proposal. The preregistered no-unused-fit condition covers complete batches too. This revision admits the next query before fitting the completed rollout and records each timed B1 cell's fit count and the first query after its final fit. The subsequent query is part of the measured cell. Equal-query PPO and the six solver strategies, timings, confirmatory thresholds and fixture protocol are unchanged. The result retains all 240 replay records so deterministic comparisons can be recomputed without running the binary. The second attempt remains intact and both of its seed sets are excluded. This third lock precedes a whole new confirmatory cohort.
