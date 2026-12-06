# W5-C2 prospective protocol — shortcut-hardened compositional transfer at 100,000 generations

One confirmatory run. All twelve inclusive seeds **62501–62512** (never executed before this lock). No retries on scientific failure, re-seeding, endpoint replacement or hidden model selection. Before building or running the confirmatory campaign, commit the SHA-256 of this protocol, all experiment and analysis sources and an opaque OS-random 256-bit holdout-bank key. Freeze and hash all training traces and checkpoints before opening the bank. Halt all gate claims on provenance, cohort, shuffle or disjointness failure.

## 0. What was done before this lock (disclosed)

**Shortcut audit of W4-M2 (read-only copy of `EVIDENCE_W4M2.tar.gz`, exact W4-M2 sealed bank and panels).** Exact-byte / whole-map on the 64 sealed W4-M2 worlds:

| Baseline | Exact byte | Whole map |
|---|---|---|
| Public wiring only (all operands zero) | 0.397% | 0% |
| Identity y = x | 0.360% | 0% |
| Public permutation of x, arguments ignored | 0.397% | 0% |
| Lookup: perfect memorisation of trained worlds, nearest (lowest-4-clause) trained world | 0.824% | 0% |
| ORACLE best trained-submask lookup (chosen with sealed labels) | 1.666% | 0% |
| ORACLE best constant per world (chosen with sealed labels) | 1.831% | 0% |
| Best linear ridge, 65 features (x, args, mask) | 0.330% | 0% |
| Best linear ridge, 513 features (+ mask×x, mask×args) | 0.330% | 0% |
| W4-M2 Gen-0 / Gen-1k / Gen-10k full | 0.390 / 0.390 / 0.392% | 0% |
| W4-M2 final static / neutral | 0.390 / 0.389% | 0% |
| W4-M2 final full (reproduced) | 91.279% | 83.337% |
| ANALYTIC grammar-aware identification (96 oracle queries on depth-2 training worlds, no evolution) | 100% | 100% |

No naive, static, Gen-0, lookup or linear shortcut exceeds 2%, so under the squad brief's own rule (harden only if a static/shortcut baseline exceeds 20%) the unseen-world family is **not** changed. The public wire permutation contributes nothing measurable by itself. The analytic row is disclosed as the identifiability ceiling: with the public grammar, 48 operands are recoverable from training worlds, so transfer in this family measures parameter recovery plus correct composition, not discovery of a new ISA. The material shortcut found was in **training**, not the bank: W4-M2's calibration probe stimulated exactly the mutated tap (privileged, mutation-aligned credit, flagged by Sol). W4-M2's 1k→10k Elo failure came from a slow uniform schedule (no operand exactly right by 10k, so mostly ties).

**Design pilots (non-confirmatory seeds only, throwaway keys, all disclosed).** Trainer sweeps on seeds 90001–90003 (variants A–K: acceptance rule, probe count/sparsity, mastery threshold, focus rule). Uniform probe+dense acceptance (A) mastered only 3/8 clauses by 100k; probe-only acceptance with 48 probes at sparsity 1/8 plus lineage-weakest Red-Queen focus (J) mastered all 8 by ~52–55k. Two full-pipeline pilots of the exact locked code path on seeds 90001–90005 with throwaway keys passed empirical G1–G4. They gave fitted Elo 1k→10k +147.4 [145.1, 149.6], 10k→50k +449.9 and 50k→100k +632.0, with all direct edges' lower bounds above zero. Sealed whole-map was 100%, the maximum naive baseline 0.81% and the maximum shuffle cell 0.41%. Pilot results are not evidence for this protocol's claims; they motivated the locked constants below.

## 1. World and representation (unchanged from W4-M2)

`environment.hpp` and `pipe.hpp` are byte-identical to W4-M2. Eight ordered clauses, each a public adjacent-wire transposition followed by six conditional XORs of learned byte operands under six argument bits; sensor stage clauses 0–3 passes one byte to actor stage 4–7; clauses compose in ascending index. Fixed target library of 48 nonzero operands (environment-internal, never given to the solver). Genome = 48 bytes (384 mutable bits). No compound-world table. The public grammar and wiring are supplied inductive bias.

## 2. Training (changes vs W4-M2 in bold)

32 lineages per arm, three arms (full, static, neutral), identical initial population. Exactly 100,000 steady-state generations per seed and arm; generation g visits lineage g mod 32 with one single-bit mutation proposal and one parent/child contest (3,125 proposals per lineage).

- **Red-Queen pacing.** A per-seed random clause order (own RNG stream). Clauses unlock one at a time. The next clause unlocks when the population EMA (0.95) of the visited parent's dense exact-byte on the depth-1 frontier world exceeds 0.90 after ≥64 observations. The depth cap starts at 1. It rises D→D+1 (up to 4, needing D+1 ≤ unlocked) when the EMA (0.97) of dense exact-byte on challenge worlds made only of mastered clauses exceeds 0.80 after ≥64 observations. Mastered clauses = the first F−1 unlocked clauses in order. The most recently unlocked clause enters challenges only as the focus. Challenge world = focus clause plus d−1 distinct mastered clauses (excluding the focus), d uniform in [1, min(D, #available+1)].
- **Focus clause.** While clauses remain locked, the frontier w.p. 1/2. Otherwise it is the visited lineage's weakest unlocked clause, judged from 8 dense depth-1 exact-byte observations per unlocked clause (ties uniform). The scheduler sees outputs only, never operands, taps or bits. The mutation's clause equals the focus clause (clause-level targeting is supplied bias, as in W4-M2).
- **Mutation-blind credit.** The world, 48 sparse probe tuples (each argument bit active w.p. 1/8, random x) and 8 dense tuples are drawn **before**, and independently of, the proposed tap and bit. They are shared by all arms. The proposal then draws tap k∈[0,6) and bit b∈[0,8) uniformly. **No probe is constructed to isolate the mutated site.**
- **Selection.** The child replaces the parent iff its total final-output bit matches over the 48 probes on the challenge world strictly exceed the parent's. Dense samples feed only the scheduler's depth mastery and the ATP bounty.
- **Controls.** Neutral: same world, probes, focus clause and birth/death events as full (it obeys full's live birth mask irrespective of fitness), but mutates an independently drawn tap and bit. Static: same contest budget, same probes and the same proposal as full, but selected on the fixed two-clause mask 17 (clauses 0 and 4). Random: the frozen initial population.
- ATP ledger identical to W4-M2 (per-organism and bath, rent, bounty from dense matches, clamped transfers, recycling on birth); integer conservation is checked every generation in every arm, and a hard stop is triggered on any drift.
- Logged: checkpoints at 0, 1k, 10k, 50k and 100k. Censuses every 1k from 51k for full and neutral. Every 1k: unlock state, depth histogram and births. A diagnostic of mean wrong operand bits versus target is written to the log only and is never read by selection.

## 3. Observer and gates

Frozen epochs 1k, 10k, 50k, 100k (all 32 organisms equally weighted). Two-sided paired Student t, seed as unit, df = 11, t = 2.20098516. Gates are conjunctive, with no optional pivot. Training support panel: **all 162 masks of popcount 1–4** (the training support), 64 dense inputs each, fixed public RNG streams.

1. **G1 Active complexity (L_eff).** Knock out each learned primitive (NOP; wiring and other taps kept) on all 70 depth-4 support worlds (64 inputs each). A site counts only if knockout strictly lowers total matched bits. For each seed, take the mean and the mean of the largest 8 of 32 site counts. Final pooled means must be strictly >8 and >16, and the paired lower 95% bounds versus each of static and neutral must be >0. Report the per-mask diagnostic.
2. **G2 Cross-epoch Elo.** Frozen all-pairs tournament of the full arm's 1k/10k/50k/100k cohorts on the 162 support worlds. For each lineage and world, compare exact-byte success counts over 64 inputs, with ties counting ½. Per-seed edge = 400·log10((W+T/2+0.5)/(L+T/2+0.5)). Fit equal-weight complete-graph least-squares ratings anchored at 1000 for 1k. For **every** adjacent step (1k→10k, 10k→50k, 50k→100k), both the fitted difference and the direct edge must have paired lower 95% bound >0 (this implies strict monotone climb). Non-gating secondary: the same on depth 2–4 support only (W4-M2-comparable).
3. **G3 Bedau–Packard activity.** Windows 51k–75k and 76k–100k, census every 1000. A type is a (clause, six operands) macro. The ceiling is the nearest-rank 99th percentile of the neutral types' integrated occupancy for that seed and window. Excess = Σ positive (occupancy − ceiling) / 25. Full − neutral must have paired lower 95% bound >0 in both windows. This measures persistent adaptive occupancy, not unbounded novelty.
4. **G4 Shortcut-free sealed transfer.** 64 distinct masks are drawn without replacement from popcount 5–8 using the committed key (stream tag `w5c2-masks`), with 256 dense inputs per world (`w5c2-inputs`). The worlds and inputs are the same for every cohort. There is no adaptation, routing or organism selection. Masks and exact affine fingerprints (zero + 56 basis vectors) must be disjoint from all 162 support worlds; the check fails closed. Exact-byte and exact whole-map (fingerprint equality, i.e. all 2⁵⁶ inputs) are scored separately. Requirements, all of them:
   - for BOTH measures, final full versus 1k, random and final static must gain ≥15 pp with paired lower 95% bound >0;
   - the pooled final full whole-map must be ≥50%;
   - **every naive shortcut baseline must score <5% exact byte on the same sealed bank**: public-wiring-only zero operands; identity; perfect lookup of the nearest trained world; best linear ridge with 65 and with 513 features; Gen-0; Gen-1k; final static; final neutral; final full forced to its first active clause;
   - the label-shuffle null must pass (below).

   The analytic identification ceiling and ORACLE upper bounds are reported but not gated.
5. **G5 Physical and audit.** Maximum integer ATP drift must be exactly 0 for every generation in all three arms, with genuine nonzero transfers and complete seed and checkpoint receipts. **Hard-fail label-shuffle gate:** within each world the 256 sealed labels are permuted by a random single 256-cycle (a derangement, `w5c2-shuffle` stream). The shuffled exact-byte rate must be <1% in **every** seed × arm × epoch cell; any cell ≥1% halts all claims. An independent read-only Codex Sol (gpt-6.2-sol) audit must return PASS. A negative or qualified verdict cannot be promoted.

## 4. Interpretation limits

This is one fixed, identifiable affine family with public grammar and one sealed bank. Passing shows that evolution under mutation-blind output-only selection and a Red-Queen curriculum recovers a shared primitive library that composes zero-shot onto unseen depth-5–8 worlds no naive shortcut can solve. It does not show discovery of a new ISA, unbounded open-endedness, or anything about original S4 biology, silicon, cryptography or acceleration. Clause-level focus and mutation targeting, sparse probe inputs and the public composition order are supplied inductive bias.
