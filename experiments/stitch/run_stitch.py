#!/usr/bin/env python3
"""Seal, run and report the registered fresh cohort."""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import secrets
import statistics
import subprocess
import sys
import time
from datetime import datetime, timezone

MANIFEST = Path("PRE_RUN_SHA256SUMS")
LOCK = Path("PREREG_RECEIPT_W6_STITCH.json")
COHORT = Path("HELDOUT_SEEDS_W6_STITCH.json")
CELLS = Path("cells")
N = 5
CONTROLS = 3
T95 = 2.7764451051977987
SOURCE = ["stitch_w6.cpp", "stitch_w6", "stitch_w6_asm.s", "ISA_RECEIPT.json",
          "preregistration_w6_stitch.md", "run_stitch.py", "raw_runs_w4a1_v1.json",
          "raw_runs_w4a1_v2.json", "preregistration_w4a1_spatial.md",
          "PRIOR_W6_STITCH_SEEDS.json", "inspect_isa.py"]
PREDICTIONS = [14592 * 64 * g for g in (600, 250, 250)]


def hashfile(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def stamp():
    return {"epoch_ns": time.time_ns(), "utc": datetime.now(timezone.utc).isoformat()}


def write(path, payload):
    with Path(path).open("x") as f:
        json.dump(payload, f, indent=2, allow_nan=False)
        f.write("\n")


def read(path):
    return json.loads(Path(path).read_text())


def precondition(condition, message):
    if not condition:
        raise RuntimeError(message)


def call(*args):
    proc = subprocess.run(args, text=True, capture_output=True)
    precondition(proc.returncode == 0, f"{args}: exit {proc.returncode}\n{proc.stderr}")
    return proc.stdout


def seal():
    precondition(not any(x.exists() for x in (MANIFEST, LOCK, COHORT, CELLS)), "workspace already opened")
    stress = json.loads(call("./stitch_w6", "self-test"))
    precondition(stress["slots"] == 16 and stress["rom_unchanged"] and stress["substitutions"] > 0
                 and stress["dce_changes"] > 0 and stress["compact_changes"] > 0 and stress["bit_diffs"] == 0, "full-ROM stress failed")
    files = {n: hashfile(n) for n in SOURCE}
    with MANIFEST.open("x") as f:
        for n, sha in files.items():
            f.write(f"{sha}  {n}\n")
    write(LOCK, {**stamp(), "manifest_sha256": hashfile(MANIFEST), "files": files,
                 "stress": stress, "heldout_present": COHORT.exists(),
                 "compiler": call("clang++", "--version").splitlines()[0],
                 "flags": "-std=c++17 -O3 -Wall -Wextra -Wpedantic",
                 "host": call("hostname").strip(),
                 "cpu": call("sysctl", "-n", "machdep.cpu.brand_string").strip()})
    print("SEALED", hashfile(MANIFEST), flush=True)


def verify_lock():
    lock = read(LOCK)
    precondition(lock["manifest_sha256"] == hashfile(MANIFEST), "manifest changed")
    manifest = "".join(f"{hashfile(n)}  {n}\n" for n in SOURCE)
    precondition(MANIFEST.read_text() == manifest, "sealed material changed")
    return lock


def cell(seed, arm, shuffled=False, occupancy=()):
    tag = f"{seed}-{arm}-{'shuffle' if shuffled else 'true'}"
    rom, raw = CELLS / f"{tag}.rom", CELLS / f"{tag}.json"
    call("./stitch_w6", str(arm), str(seed), "shuffle" if shuffled else "true", str(rom),
         str(raw), *map(str, occupancy))
    row = read(raw)
    precondition((row["seed"], row["arm_id"], row["label_shuffle"]) == (seed, arm, shuffled),
                 f"incorrect cell identity {tag}")
    precondition(rom.stat().st_size == 512 and hashfile(rom) == row["rom_sha256"],
                 f"ROM size or digest disagreement: {tag}")
    precondition(row["rom_frozen_epoch_ns"] < row["heldout_first_epoch_ns"], f"firewall failed: {tag}")
    precondition(row["fitness_predictions"] == PREDICTIONS, f"prediction budget mismatch: {tag}")
    precondition(rewrites_ok(row), f"rewrite verification failed: {tag}")
    precondition(diagnostics_ok(row), f"diagnostic accounting failed: {tag}")
    precondition(row["max_tile_drift"] == row["max_global_drift"] == 0, f"ATP drift: {tag}")
    print(tag, "cold", round(accuracy(row, 1), 6), "warm", round(accuracy(row, 2), 6),
          "rewrites", row["rewrite_checks"], "slots", row["library_slots"], flush=True)
    return {"row": row, "rom": str(rom), "raw": str(raw), "raw_sha256": hashfile(raw)}


def rewrites_ok(row):
    changed = sum(row[k] for k in ("substitutions_all", "dce_changes", "compact_changes"))
    return (row["rewrite_checks"] == changed == sum(row["phase_rewrite_checks"])
            and row["rewrite_domain_inputs"] == 4096 and row["rewrite_bit_diffs"] == 0
            and row["compact_calls"] == sum(row["phase_compact_calls"])
            and row["compact_changes"] == sum(row["phase_compact_changes"])
            and all(calls >= changes > 0
                    for calls, changes in zip(row["phase_compact_calls"], row["phase_compact_changes"])))


def diagnostics_ok(row):
    tables = sum(row[k] for k in ("startup_body_truth_tables", "sleep_body_truth_tables",
                                   "discovery_body_truth_tables"))
    return (row["startup_body_truth_tables"] == 1080
            and tables == row["lifecycle_body_truth_tables"]
            and row["total_diagnostic_vm_predictions"] ==
                tables * 256 + row["rewrite_checks"] * 8192 + sum(row["diagnostic_predictions"]))


def accuracy(row, phase):
    return sum(winner["sealed_correct"] for winner in row["winners"][phase]) / 1024


def paired(values):
    avg = statistics.mean(values)
    half = T95 * statistics.stdev(values) / (len(values) ** 0.5)
    return {"n": len(values), "mean_pp": avg, "ci95_pp": [avg - half, avg + half],
            "paired_deltas_pp": values, "positive_pairs": sum(x > 0 for x in values),
            "at_least_15_pp_and_positive_ci_all_pairs": avg >= 15 and avg - half > 0
                                                      and all(x > 0 for x in values)}


def gen_stats(values, horizon):
    precondition(all(1 <= g <= horizon + 1 for g in values), "invalid solve/censor coding")
    solved = [g for g in values if g <= horizon]
    return {"horizon": horizon, "tasks": len(values), "solves": len(solved),
            "censored": len(values) - len(solved),
            "solved_only_mean": statistics.mean(solved) if solved else None,
            "solved_only_median": statistics.median(solved) if solved else None}


def historical():
    output = {}
    for v in (1, 2):
        rows = read(f"raw_runs_w4a1_v{v}.json")["runs"]
        output[f"v{v}"] = {
            str(arm): {phase: gen_stats([g for r in rows if r["arm_id"] == arm and not r["label_shuffle"]
                                        for g in r[f"{phase}_gens_to_80"]], 200)
                       for phase in ("cold", "warm")}
            for arm in range(4)
        }
    return output


def run():
    lock = verify_lock()
    precondition(not COHORT.exists() and not CELLS.exists(), "held-out workspace already opened")
    precondition(os.environ.get("OMP_NUM_THREADS") == "1", "single-threaded cells required")
    precondition(call("hostname").strip() == lock["host"], "wrong run host")
    historical = read("PRIOR_W6_STITCH_SEEDS.json")
    used = set(range(20261206, 20261216)) | {909003} | set(historical["confirmatory"] + historical["shuffle"])
    def fresh():
        seed = secrets.randbits(32)
        while not seed or seed in used:
            seed = secrets.randbits(32)
        used.add(seed)
        return seed
    seeds = [fresh() for _ in range(N)]
    shuffles = [fresh() for _ in range(CONTROLS)]
    cohort_stamp = stamp()
    precondition(cohort_stamp["epoch_ns"] > lock["epoch_ns"], "cohort lock order")
    write(COHORT, {**cohort_stamp, "manifest_sha256": hashfile(MANIFEST),
                   "confirmatory": seeds, "shuffle": shuffles})
    CELLS.mkdir()
    receipts = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        # Start the paired source occupancy arms first. Their only downstream
        # information is the source-phase slot count used to match Arm 6.
        tasks = {pool.submit(cell, seed, arm): (seed, arm) for arm in (3, 0, 1, 2, 4, 5) for seed in seeds}
        tasks.update({pool.submit(cell, seed, 3, True): (seed, None) for seed in shuffles})
        while tasks:
            done, _ = concurrent.futures.wait(tasks, return_when=concurrent.futures.FIRST_COMPLETED)
            for task in done:
                seed, arm = tasks.pop(task)
                receipt = task.result()
                receipts.append(receipt)
                if arm == 3:
                    occupancy = receipt["row"]["occupancy"]
                    tasks[pool.submit(cell, seed, 6, False, occupancy)] = (seed, 6)
    result = summarise(receipts, seeds, shuffles, lock)
    write("RESULT_W6_STITCH.json", result)
    print("COMPLETE", result["verdict"], result["gates"], flush=True)


def summarise(receipts, seeds, shuffles, lock):
    true = {(x["row"]["seed"], x["row"]["arm_id"]): x["row"] for x in receipts if not x["row"]["label_shuffle"]}
    null = {x["row"]["seed"]: x["row"] for x in receipts if x["row"]["label_shuffle"]}
    precondition(set(true) == {(s, a) for s in seeds for a in range(7)}
                 and set(null) == set(shuffles) and len(receipts) == N * 7 + CONTROLS, "cell set mismatch")
    metrics = {}
    for arm in range(7):
        rows = [true[s, arm] for s in seeds]
        metrics[str(arm)] = {
            phase: {"sealed_accuracy": statistics.mean(accuracy(r, phase_id) for r in rows),
                    "final_sealed_80_solves": sum(w["sealed_correct"] >= 52 for r in rows for w in r["winners"][phase_id]),
                    "final_sealed_64_of_64": sum(w["sealed_correct"] == 64 for r in rows for w in r["winners"][phase_id]),
                    "final_full_domain_solves": sum(w["full_domain_correct"] == 4096 for r in rows for w in r["winners"][phase_id]),
                    "adaptation": gen_stats([g for r in rows for g in r[f"{phase}_gens_to_80"]], 250)}
            for phase, phase_id in (("cold", 1), ("warm", 2))
        }
    contrasts = {
        phase: {str(arm): paired([100 * (accuracy(true[seed, 3], idx) - accuracy(true[seed, arm], idx))
                                for seed in seeds])
                for arm in (0, 1, 2, 4, 5, 6)}
        for phase, idx in (("cold", 1), ("warm", 2))
    }
    eligible = [winner for seed in seeds for winner in true[seed, 3]["winners"][1]
                if winner["sealed_correct"] >= 52 and winner["causal_codons_sealed"] > 0]
    causal_ops = sum(w["causal_ops_sealed"] for w in eligible)
    causal_codons = sum(w["causal_codons_sealed"] for w in eligible)
    ratio = causal_ops / causal_codons if causal_codons else None
    rows = list(true.values()) + list(null.values())
    isa = read("ISA_RECEIPT.json")
    null_acc = {str(s): [accuracy(null[s], i) for i in range(3)] for s in shuffles}
    rewrite = sum(r["rewrite_checks"] for r in rows)
    def invocations_ok(r):
        short = [11, 4, 4] if r["arm_id"] in (2, 5) else [0, 0, 0]
        predicted = [14592 * (g + 3 * k) for g, k in zip((600, 250, 250), short)]
        teacher = [14592 * 64 * k if r["arm_id"] == 5 else 0 for k in short]
        return r["fitness_invocations"] == predicted and r["teacher_label_comparisons"] == teacher
    gates = {
        "G1": verify_lock() == lock and read(COHORT)["epoch_ns"] > lock["epoch_ns"],
        "G2": all(r["rom_frozen_epoch_ns"] < r["heldout_first_epoch_ns"] for r in rows)
              and all(r["max_train_heldout_overlap"] < 0.35 for r in true.values()),
        "G3": lock["stress"]["rom_unchanged"] and lock["stress"]["bit_diffs"] == 0
              and rewrite > 0 and all(rewrites_ok(r) for r in rows),
        "G4": all(r["library_bytes"] == 512 and r["max_tile_drift"] == r["max_global_drift"] == 0
                  for r in rows) and isa["all_checked_routines_division_free"],
        "G5": all(r["fitness_predictions"] == PREDICTIONS and invocations_ok(r) and diagnostics_ok(r) for r in rows)
              and all(true[s, 3]["occupancy"] == true[s, 6]["occupancy"] for s in seeds),
        "G6": all(c[str(a)]["at_least_15_pp_and_positive_ci_all_pairs"]
                  for c in contrasts.values() for a in range(3)) and ratio is not None and ratio > 1.5,
        "G7": all(x < .12 for v in null_acc.values() for x in v)
              and all(w["full_domain_correct"] is not None for r in true.values()
                      for phase in r["winners"] for w in phase),
    }
    return {**stamp(), "verdict": "PASS" if all(gates.values()) else "FAIL",
            "gates": gates, "cohort_sha256": hashfile(COHORT), "metrics": metrics,
            "paired_95ci": contrasts, "shuffle_sealed_accuracy": null_acc,
            "historical_stage1_censor_correction": historical(),
            "cold_solved_causal_ratio": {"eligible_winners": len(eligible), "causal_ops": causal_ops,
                                         "causal_codons": causal_codons, "pooled": ratio},
            "rewrites_checked": rewrite, "rewrite_bit_diffs": sum(r["rewrite_bit_diffs"] for r in rows),
            "diagnostic_vm_predictions": sum(r["total_diagnostic_vm_predictions"] for r in rows),
            "compaction_calls": sum(r["compact_calls"] for r in rows),
            "compaction_changes": sum(r["compact_changes"] for r in rows),
            "pre_run_manifest_sha256": hashfile(MANIFEST),
            "raw_receipts": sorted(receipts, key=lambda x: (x["row"]["seed"], x["row"]["arm_id"])),
            "provenance": {
                "cpu": "[Measured] C++ CPU simulation; 512-byte retained ROM image per cell",
                "receipts": "[Measured] raw prediction and comparison counts, timings, ATP, rewrite coverage",
                "statistics": "[Derived] paired t intervals, censored generation summaries, causal-count ratios",
                "padded_fitness_lanes": "[Derived] 64 * fitness invocations; only 16 meaningful lanes per bottleneck call",
                "task_label_fitness_comparisons": "[Derived] fitness predictions minus teacher comparisons",
                "sleep_verification_predictions": "[Derived] 2 * 4096 * rewrite checks",
                "semantic_body_predictions": "[Derived] 256 * body truth-table calls, split into startup, Sleep and postfreeze block discovery",
                "compaction": "[Measured] all calls, byte-identical no-ops, and changed compactions exhaustively verified, by phase",
                "task_overlaps": "[Measured] post-freeze truth-function diagnostic, outside scored budgets",
            }}


if __name__ == "__main__":
    {"seal": seal, "run": run}[sys.argv[1]]()
