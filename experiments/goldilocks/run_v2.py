#!/usr/bin/env python3
from datetime import datetime, timezone
import hashlib
import itertools
import json
import math
import os
from pathlib import Path
import secrets
import statistics
import subprocess
import sys
from fixture_audit import inspect_true

FAMILIES = ("tree", "protocol")
ARMS = ("A", "B1", "B2", "B3", "B4", "C")
QUERIES = 245760
WALL_MS = 150.0
FULL = 620
AUDIT_STRATA = 512
TRIALS = 8 * AUDIT_STRATA
SEEDS = 10
ALPHA = 0.01
# Exact two-sided 95% Student-t critical value for df = SEEDS - 1 = 9
T_CRIT_DF9 = 2.2621571627409915

SHA_PATH = Path("PRE_RUN_SHA256SUMS")
RECEIPT_PATH = Path("PREREG_RECEIPT_W6_GOLDILOCKS.json")
SEEDS_PATH = Path("HELDOUT_SEEDS_W6_GOLDILOCKS.json")
MATERIAL = (
    "preregistration_w6_goldilocks.md",
    "goldilocks_v2.hpp",
    "search_v2.hpp",
    "main_v2.cpp",
    "run_v2.py",
    "goldilocks_v2",
    "DEV_W5A1.json",
    "fixture_audit.py",
    "PRIOR_HELDOUT_SEEDS_W5A1.json",
    "PRIOR_ABORTED_W6_SEEDS.json",
    "PRIOR_ABORTED_W6_INJECTED_SEEDS.json",
    "PRIOR_ATTEMPT2_W6_SEEDS.json",
    "PRIOR_ATTEMPT2_W6_INJECTED_SEEDS.json",
    "verify_hard_fail_v2.py",
    "preregistration_w5a1.md",
)


def utc():
    return datetime.now(timezone.utc).isoformat()


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def json_write(path, content):
    path = Path(path)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(content, indent=2, allow_nan=False) + "\n")
    tmp.replace(path)


def command(*args):
    proc = subprocess.run(args, text=True, capture_output=True)
    if proc.returncode:
        raise RuntimeError(f"{args} exit {proc.returncode}: {proc.stderr}")
    return proc.stdout


def source_check():
    return command("./goldilocks_v2", "self-test").strip()


def clopper_pearson(k, n, alpha=0.05):
    def binom_tail_upper(p):
        return sum(math.comb(n, i) * (p ** i) * ((1.0 - p) ** (n - i)) for i in range(k, n + 1))

    def binom_tail_lower(p):
        return sum(math.comb(n, i) * (p ** i) * ((1.0 - p) ** (n - i)) for i in range(0, k + 1))

    if k == 0:
        lo = 0.0
    else:
        a, b = 0.0, 1.0
        for _ in range(80):
            m = 0.5 * (a + b)
            if binom_tail_upper(m) < alpha / 2.0:
                a = m
            else:
                b = m
        lo = 0.5 * (a + b)
    if k == n:
        hi = 1.0
    else:
        a, b = 0.0, 1.0
        for _ in range(80):
            m = 0.5 * (a + b)
            if binom_tail_lower(m) > alpha / 2.0:
                a = m
            else:
                b = m
        hi = 0.5 * (a + b)
    return [lo, hi]


def paired_stats(diffs):
    n = len(diffs)
    assert n == SEEDS
    mean = statistics.mean(diffs)
    sd = statistics.stdev(diffs)
    se = sd / math.sqrt(n)
    half = T_CRIT_DF9 * se
    obs = abs(mean)
    ge = 0
    total = 1 << n
    for mask in range(total):
        s = 0.0
        for i, d in enumerate(diffs):
            s += d if ((mask >> i) & 1) else -d
        if abs(s / n) >= obs - 1e-12:
            ge += 1
    return {
        "n_pairs": n,
        "mean": mean,
        "sd": sd,
        "ci95_paired_student_t": [mean - half, mean + half],
        "exact_two_sided_sign_flip_p": ge / total,
        "differences": diffs,
    }


def sorted_divergence(hist):
    warp_max_sum = 0
    fill = 0
    wmax = 0
    total = 0
    for length, count in enumerate(hist):
        if count == 0:
            continue
        total += length * count
        rem = count
        if fill > 0:
            take = min(32 - fill, rem)
            wmax = max(wmax, length)
            fill += take
            rem -= take
            if fill == 32:
                warp_max_sum += wmax
                fill = 0
                wmax = 0
        full_warps = rem // 32
        warp_max_sum += full_warps * length
        rem %= 32
        if rem > 0:
            fill = rem
            wmax = length
    assert fill == 0
    return (32.0 * warp_max_sum) / total


def validate_row(row, expected_queries=None):
    if expected_queries is not None and row["queries"] != expected_queries:
        raise RuntimeError(f'unequal query count: {row["queries"]} != {expected_queries}')
    if row["queries"] <= 0 or row["queries"] % 2 != 0:
        raise RuntimeError(f'invalid query count: {row["queries"]}')
    if row["audit_trials"] != TRIALS:
        raise RuntimeError("unequal audit count")
    if sum(row["trace_histogram"]) != row["queries"] * 16:
        raise RuntimeError("trace count mismatch")
    if sum(i * n for i, n in enumerate(row["trace_histogram"])) != row["trace_sum"]:
        raise RuntimeError("trace sum mismatch")
    if row["atp_granted"] != row["atp_paid"] + row["atp_balance"]:
        raise RuntimeError("ATP balance drift")


def run_arm_eval(path, arm, seed, setting, injected=False):
    mode = "solve-injected" if injected else "solve"
    row = json.loads(command("./goldilocks_v2", mode, str(path), arm, str(seed), str(QUERIES), str(setting)))
    validate_row(row, expected_queries=QUERIES)
    return row


def run_arm_time(path, arm, seed, setting):
    row = json.loads(command("./goldilocks_v2", "solve-time", str(path), arm, str(seed), str(WALL_MS), str(setting)))
    validate_row(row, expected_queries=None)
    if not 0.148 <= row["elapsed_seconds"] <= WALL_MS / 1000:
        raise RuntimeError(f"cell outside registered completion window: {arm} {path}")
    fits = max(0, (row["queries"] - 33) // 128) if arm == "B1" else 0
    last_fit_query = 33 + 128 * fits if fits else 0
    if row["ppo_timed_fits"] != fits or row["ppo_last_fit_next_query"] != last_fit_query:
        raise RuntimeError(f"timed PPO fit/query mismatch: {arm} {path}")
    return row


def shuffle_threshold(cells):
    # Exact fixed-point mass function of uniform S_8, Chernoff slope 0.18, Bonferroni FWER <= 0.01
    derangements = [1, 0]
    for i in range(2, 9):
        derangements.append((i - 1) * (derangements[i - 1] + derangements[i - 2]))
    slope = 0.18
    mgf = sum(math.comb(8, j) * derangements[8 - j] * math.exp(slope * j)
              for j in range(9)) / math.factorial(8)
    cutoff = math.ceil((AUDIT_STRATA * math.log(mgf) + math.log(cells / ALPHA)) / slope)
    fwer = cells * math.exp(AUDIT_STRATA * math.log(mgf) - slope * cutoff)
    return cutoff, fwer


def reject(label_correct, threshold):
    return label_correct >= threshold


def pilot():
    result_path = Path("DEV_W5A1.json")
    if result_path.exists():
        raise RuntimeError("DEV_W5A1.json already exists")
    st = source_check()
    directory = Path("development")
    directory.mkdir(exist_ok=True)
    eval_rows = []
    time_rows = []
    for index in range(3):
        for f, family in enumerate(FAMILIES):
            path = directory / f"{family}-{index}.gl2"
            command("./goldilocks_v2", "generate", family, str(700001 + 2 * index + f), "0", "0", "true", str(path))
            for arm in ARMS:
                for setting in range(3) if arm == "B1" else [1]:
                    seed = str(800001 + 4 * index + 2 * f)
                    row = run_arm_eval(path, arm, seed, setting)
                    eval_rows.append({"family": family, "dev": index, "arm": arm, "setting": setting, **row})

    def score_ppo(setting):
        rs = [r for r in eval_rows if r["arm"] == "B1" and r["setting"] == setting]
        return (
            sum(bool(r["first_exact"]) for r in rs),
            sum(r["points"] for r in rs),
            -sum(r["first_exact"] or (QUERIES + 1) for r in rs),
            -setting,
        )

    selected = max(range(3), key=score_ppo)
    for index in range(3):
        for f, family in enumerate(FAMILIES):
            path = directory / f"{family}-{index}.gl2"
            for arm in ARMS:
                seed = str(800001 + 4 * index + 2 * f)
                row = run_arm_time(path, arm, seed, selected if arm == "B1" else 1)
                time_rows.append({"family": family, "dev": index, "arm": arm, "setting": selected if arm == "B1" else 1, **row})

    json_write(result_path, {
        "utc": utc(),
        "self_test": st,
        "queries": QUERIES,
        "wall_ms": WALL_MS,
        "selected_ppo_setting": selected,
        "eval_rows": eval_rows,
        "time_rows": time_rows,
    })
    print("DEV COMPLETE · selected_ppo_setting =", selected, flush=True)
    for label, rset in (("EQUAL-EVAL", eval_rows), ("EQUAL-WALL-CLOCK", time_rows)):
        print(f"--- {label} ---", flush=True)
        for family, arm in itertools.product(FAMILIES, ARMS):
            rs = [r for r in rset if r["family"] == family and r["arm"] == arm and (arm != "B1" or r["setting"] == selected)]
            print(
                f'  {family:8s} {arm:2s}: exact={sum(bool(x["first_exact"]) for x in rs)}/{len(rs)} '
                f'score={statistics.mean(x["points"]/FULL for x in rs)*100:6.2f}% '
                f'audit={statistics.mean(x["audit_correct"]/TRIALS for x in rs)*100:6.2f}% '
                f'evals={statistics.mean(x["queries"] for x in rs):8.0f} '
                f'ms={statistics.mean(x["elapsed_seconds"]*1000 for x in rs):6.2f}',
                flush=True,
            )


def lock():
    if SHA_PATH.exists():
        raise RuntimeError("preregistration already sealed")
    if SEEDS_PATH.exists():
        raise RuntimeError("held-out seeds present at seal time")
    if Path("heldout").exists():
        raise RuntimeError("held-out fixtures exist before lock")
    st = source_check()
    lines = "".join(f"{digest(name)}  {name}\n" for name in MATERIAL)
    SHA_PATH.write_text(lines)
    receipt = {
        "utc": utc(),
        "prereg_manifest_sha256": digest(SHA_PATH),
        "heldout_exists_at_lock": SEEDS_PATH.exists(),
        "fixture_directory_exists_at_lock": Path("heldout").exists(),
        "pre_lock_self_test": st,
        "files": {name: digest(name) for name in MATERIAL},
    }
    json_write(RECEIPT_PATH, receipt)
    print("SEALED PRE_RUN_SHA256SUMS =", receipt["prereg_manifest_sha256"], flush=True)


def verify_lock():
    if not SHA_PATH.exists() or not RECEIPT_PATH.exists():
        raise RuntimeError("preregistration not sealed")
    receipt = json.loads(RECEIPT_PATH.read_text())
    if digest(SHA_PATH) != receipt["prereg_manifest_sha256"]:
        raise RuntimeError("manifest sha256 mismatch")
    for line in SHA_PATH.read_text().splitlines():
        expected_hash, name = line.split("  ", 1)
        if digest(name) != expected_hash:
            raise RuntimeError(f"sealed file modified: {name}")
    return receipt


def summarize_showdown(rows, is_wall_clock=False):
    summary = {}
    for family in FAMILIES:
        by_arm = {arm: sorted([r for r in rows if r["family"] == family and r["arm"] == arm],
                              key=lambda x: x["seed_index"]) for arm in ARMS}
        for arm, group in by_arm.items():
            if [r["seed_index"] for r in group] != list(range(SEEDS)):
                raise RuntimeError(f"missing or duplicated paired cell: {family}/{arm}")
            if [r["fixture_sha256"] for r in group] != [r["fixture_sha256"] for r in by_arm["A"]]:
                raise RuntimeError(f"mismatched paired fixtures: {family}/{arm}")
        arms_out = {}
        for arm in ARMS:
            rs = by_arm[arm]
            exact_flags = [1 if (r["points"] == FULL and r["audit_correct"] == TRIALS) else 0 for r in rs]
            exact_count = sum(exact_flags)
            cap = (QUERIES + 1) if not is_wall_clock else (max(r["queries"] for r in rs) + 1)
            capped_first = [r["first_exact"] if r["first_exact"] > 0 else cap for r in rs]
            indep = [r["trace_sum"] / (r["queries"] * 16.0) for r in rs]
            wmax = [r["warp_max_sum"] / (r["queries"] * 16.0 / 32.0) for r in rs]
            div = [(32.0 * r["warp_max_sum"]) / r["trace_sum"] for r in rs]
            sdiv = [sorted_divergence(r["trace_histogram"]) for r in rs]
            arms_out[arm] = {
                "exact": exact_count,
                "exact_rate": exact_count / SEEDS,
                "exact_rate_ci95_clopper_pearson": clopper_pearson(exact_count, SEEDS),
                "mean_score": statistics.mean(r["points"] / FULL for r in rs),
                "mean_audit_accuracy": statistics.mean(r["audit_correct"] / TRIALS for r in rs),
                "mean_composite_audit_accuracy": statistics.mean(r["composite_audit_correct"] / r["composite_audit_trials"] for r in rs),
                "mean_queries": statistics.mean(r["queries"] for r in rs),
                "mean_capped_first_exact": statistics.mean(capped_first),
                "mean_elapsed_seconds": statistics.mean(r["elapsed_seconds"] for r in rs),
                "mean_independent_lane_steps": statistics.mean(indep),
                "mean_warp_max_steps": statistics.mean(wmax),
                "mean_divergence_factor": statistics.mean(div),
                "mean_length_sorted_divergence_factor": statistics.mean(sdiv),
                "length_sorted_divergence_provenance": "[Derived] counterfactual 32-lane packing by sorted measured trace histogram; no timed sorted run",
                "total_meme_writes": sum(r["meme_writes"] for r in rs),
                "total_meme_calls": sum(r["meme_calls"] for r in rs),
                "total_meme_uptakes": sum(r["meme_uptakes"] for r in rs),
                "max_atp_drift": max(abs(r["atp_granted"] - (r["atp_paid"] + r["atp_balance"])) for r in rs),
            }

        controls = ("B1", "B2", "B3", "B4", "C")
        contrasts = {}
        ra = by_arm["A"]
        for ctrl in controls:
            rc = by_arm[ctrl]
            score_diffs = [(a["points"] - c["points"]) / FULL for a, c in zip(ra, rc)]
            exact_diffs = [
                (1 if (a["points"] == FULL and a["audit_correct"] == TRIALS) else 0)
                - (1 if (c["points"] == FULL and c["audit_correct"] == TRIALS) else 0)
                for a, c in zip(ra, rc)
            ]
            audit_diffs = [(a["audit_correct"] - c["audit_correct"]) / TRIALS for a, c in zip(ra, rc)]
            comp_diffs = [(a["composite_audit_correct"] - c["composite_audit_correct"]) / a["composite_audit_trials"] for a, c in zip(ra, rc)]
            entry = {
                "score": paired_stats(score_diffs),
                "exact": paired_stats(exact_diffs),
                "audit_accuracy": paired_stats(audit_diffs),
                "composite_audit_accuracy": paired_stats(comp_diffs),
            }
            if not is_wall_clock:
                q_saved = [
                    (c["first_exact"] if c["first_exact"] > 0 else QUERIES + 1)
                    - (a["first_exact"] if a["first_exact"] > 0 else QUERIES + 1)
                    for a, c in zip(ra, rc)
                ]
                entry["queries_saved"] = paired_stats(q_saved)
            contrasts[ctrl] = entry

        # Per-seed max across ALL FIVE controls (B1, B2, B3, B4, C)
        max_score_diffs, max_exact_diffs, max_audit_diffs, max_comp_diffs, max_qsaved = [], [], [], [], []
        for i in range(SEEDS):
            a = ra[i]
            cs = [by_arm[ctrl][i] for ctrl in controls]
            max_score_diffs.append((a["points"] - max(c["points"] for c in cs)) / FULL)
            a_ex = 1 if (a["points"] == FULL and a["audit_correct"] == TRIALS) else 0
            c_ex = max(1 if (c["points"] == FULL and c["audit_correct"] == TRIALS) else 0 for c in cs)
            max_exact_diffs.append(a_ex - c_ex)
            max_audit_diffs.append((a["audit_correct"] - max(c["audit_correct"] for c in cs)) / TRIALS)
            max_comp_diffs.append((a["composite_audit_correct"] - max(c["composite_audit_correct"] for c in cs)) / a["composite_audit_trials"])
            if not is_wall_clock:
                min_c_first = min(c["first_exact"] if c["first_exact"] > 0 else QUERIES + 1 for c in cs)
                a_first = a["first_exact"] if a["first_exact"] > 0 else QUERIES + 1
                max_qsaved.append(min_c_first - a_first)
        max_entry = {
            "score": paired_stats(max_score_diffs),
            "exact": paired_stats(max_exact_diffs),
            "audit_accuracy": paired_stats(max_audit_diffs),
            "composite_audit_accuracy": paired_stats(max_comp_diffs),
        }
        if not is_wall_clock:
            max_entry["queries_saved"] = paired_stats(max_qsaved)
        contrasts["max_all_5_controls"] = max_entry

        summary[family] = {"arms": arms_out, "a_minus_controls": contrasts}
    return summary


def run():
    receipt = verify_lock()
    if os.environ.get("OMP_NUM_THREADS") != "1":
        raise RuntimeError("OMP_NUM_THREADS must be set to 1")
    st = source_check()
    dev = json.loads(Path("DEV_W5A1.json").read_text())
    setting = dev["selected_ppo_setting"]

    if SEEDS_PATH.exists():
        raise RuntimeError("HELDOUT_SEEDS_W6_GOLDILOCKS.json already exists")
    seed_records = []
    old = {int(seed)
           for name in ("PRIOR_HELDOUT_SEEDS_W5A1.json", "PRIOR_ABORTED_W6_SEEDS.json",
                        "PRIOR_ABORTED_W6_INJECTED_SEEDS.json", "PRIOR_ATTEMPT2_W6_SEEDS.json",
                        "PRIOR_ATTEMPT2_W6_INJECTED_SEEDS.json")
           for row in json.loads(Path(name).read_text())["seeds"]
           for seeds in row["families"].values() for seed in seeds.values()}
    used = old | set(range(700001, 700007))
    def fresh():
        seed = secrets.randbits(64)
        while not seed or seed in used:
            seed = secrets.randbits(64)
        used.add(seed)
        return seed
    for i in range(SEEDS):
        fams = {}
        for family in FAMILIES:
            fams[family] = {
                "target": fresh(),
                "train_shuffle": fresh(),
                "audit_shuffle": fresh(),
                "search": fresh(),
            }
        seed_records.append({"index": i, "families": fams})
    held = {"utc": utc(), "prereg_manifest_sha256": receipt["prereg_manifest_sha256"], "seeds": seed_records}
    json_write(SEEDS_PATH, held)
    seed_seal = digest(SEEDS_PATH)
    Path("HELDOUT_SEEDS_W6_GOLDILOCKS.sha256").write_text(f"{seed_seal}  {SEEDS_PATH.name}\n")

    directory = Path("heldout")
    directory.mkdir(exist_ok=True)
    raw = Path("HELDOUT_ROWS_W6_GOLDILOCKS.jsonl")
    if raw.exists():
        raise RuntimeError("HELDOUT_ROWS_W6_GOLDILOCKS.jsonl already exists")

    shuffle_cells = SEEDS * len(FAMILIES) * len(ARMS)
    cutoff, fwer = shuffle_threshold(shuffle_cells)
    injected = os.environ.get("W6_GOLDILOCKS_INJECT_PERFECT_SHUFFLE") == "1"
    negative = Path("INJECTED_ORACLE_RECEIPT.json")
    if not injected:
        control = json.loads(negative.read_text())
        if (control["manifest_sha256"] != receipt["prereg_manifest_sha256"]
                or control["exit_status"] != 42 or control["true_fixtures"] != 0
                or control["injected_audit_correct"] != TRIALS):
            raise RuntimeError("isolated injected oracle did not reach the hard-fail path")
        injection_seeds = json.loads(Path("injected_negative_control", SEEDS_PATH).read_text())
        prior = {v for rec in injection_seeds["seeds"] for row in rec["families"].values() for v in row.values()}
        if prior & {v for rec in seed_records for row in rec["families"].values() for v in row.values()}:
            raise RuntimeError("injected and confirmatory seed overlap")

    host = command("hostname").strip()
    base = {
        "name": "GOLDILOCKS-V2",
        "squad": "W6-FIX Goldilocks",
        "host": host,
        "started_utc": utc(),
        "preregistration": receipt,
        "heldout_sha256": seed_seal,
        "seed_pairs": SEEDS,
        "queries_per_cell": QUERIES,
        "wall_clock_ms_per_cell": WALL_MS,
        "ppo_setting": setting,
        "self_test": st,
        "omp_num_threads": os.environ["OMP_NUM_THREADS"],
        "compiler": command("clang++", "--version").splitlines()[0],
        "flags": "-std=c++17 -O3 -Wall -Wextra -Wpedantic",
        "cpu": command("sysctl", "-n", "machdep.cpu.brand_string").strip(),
        "provenance": {
            "raw": "[Measured] solver outcomes, audit counts, work, queries, ATP and monotonic search elapsed",
            "statistics": "[Derived] paired contrasts and marginal intervals from raw rows",
            "shuffle_cutoff": "[Derived] S8 fixed-point Chernoff upper bound",
            "wall_budget": "[Measured] search window includes arm initialisation and loop finalisation; 150 ms watchdog; 148 ms cooperative stop; fixture I/O, verifier table precompute and post-search audits outside",
        },
        "confidence_intervals": {
            "paired": f"Student t with df={SEEDS-1}, two-sided 95% (t={T_CRIT_DF9:.6f})",
            "exact_rates": "exact two-sided Clopper-Pearson 95%",
            "randomization": f"exact all {1<<SEEDS} paired sign flips (min two-sided p={2/(1<<SEEDS):.6f})",
        },
        "shuffle": {
            "chance": 0.125,
            "audit_strata": AUDIT_STRATA,
            "audit_trials": TRIALS,
            "cutoff_reject_gte": cutoff,
            "bonferroni_chernoff_fwer_upper": fwer,
            "injected_oracle_execution": None if injected else control,
        },
    }

    reference = Path("development_reference")
    reference.mkdir(exist_ok=True)
    seen_targets = {f: set() for f in FAMILIES}
    for i in range(3):
        for f, family in enumerate(FAMILIES):
            path = reference / f"{family}-{i}.gl2"
            command("./goldilocks_v2", "generate", family, str(700001 + 2*i + f), "0", "0", "true", str(path))
            target, _ = inspect_true(path, family)
            seen_targets[family].add(target)

    protocol_fixture_checks = []
    def run_eval_stage(mode):
        rows = []
        for record in held["seeds"]:
            for family, seeds in record["families"].items():
                path = directory / f'{mode}-{family}-{record["index"]}.gl2'
                command("./goldilocks_v2", "generate", family, str(seeds["target"]),
                        str(seeds["train_shuffle"]), str(seeds["audit_shuffle"]), mode, str(path))
                fhash = digest(path)
                if mode == "true":
                    target_genome, overlap = inspect_true(path, family)
                    if target_genome in seen_targets[family]:
                        raise RuntimeError(f"target genome reused: {path}")
                    seen_targets[family].add(target_genome)
                    if family == "protocol":
                        protocol_fixture_checks.append({
                            "fixture_sha256": fhash, "strata_checked": AUDIT_STRATA,
                            "overlaps_or_duplicate_states": overlap,
                        })
                for arm in ARMS:
                    row = run_arm_eval(path, arm, seeds["search"], setting,
                                      injected=injected and mode == "shuffle" and not rows)
                    row.update({
                        "showdown": "equal_eval",
                        "mode": mode,
                        "family": family,
                        "seed_index": record["index"],
                        "arm": arm,
                        "fixture_sha256": fhash,
                    })
                    with raw.open("a") as stream:
                        stream.write(json.dumps(row, separators=(",", ":")) + "\n")
                    rows.append(row)
                print(utc(), "equal_eval", mode, family, record["index"], flush=True)
        return rows

    # STAGE 1: Hard-fail label-shuffle gate FIRST (zero true-label fixtures exist yet!)
    shuffle_rows = run_eval_stage("shuffle")
    failures = [{k: r[k] for k in ("family", "seed_index", "arm", "audit_correct")}
                for r in shuffle_rows if reject(r["audit_correct"], cutoff)]
    base["shuffle"].update({
        "max_correct": max(r["audit_correct"] for r in shuffle_rows),
        "mean_correct": statistics.mean(r["audit_correct"] for r in shuffle_rows),
        "cells": len(shuffle_rows),
        "failures": failures,
        "passed": not failures,
    })
    if failures:
        json_write("RESULT_W6_GOLDILOCKS.json", {
            **base,
            "verdict": "KILL",
            "status": "BLOCKED_LEAK",
            "completed_utc": utc(),
            "shuffle_rows": shuffle_rows,
        })
        raise SystemExit(42)

    # STAGE 2: Equal-evaluation showdown (120 true cells)
    eval_rows = run_eval_stage("true")

    # STAGE 3: Equal-wall-clock showdown (120 true cells on the exact same held-out fixtures)
    wall_rows = []
    for record in held["seeds"]:
        for family, seeds in record["families"].items():
            path = directory / f'true-{family}-{record["index"]}.gl2'
            fhash = digest(path)
            for arm in ARMS:
                row = run_arm_time(path, arm, seeds["search"], setting)
                row.update({
                    "showdown": "equal_wall_clock",
                    "mode": "true",
                    "family": family,
                    "seed_index": record["index"],
                    "arm": arm,
                    "fixture_sha256": fhash,
                })
                with raw.open("a") as stream:
                    stream.write(json.dumps(row, separators=(",", ":")) + "\n")
                wall_rows.append(row)
            print(utc(), "equal_wall_clock", "true", family, record["index"], flush=True)

    eval_metrics = summarize_showdown(eval_rows, is_wall_clock=False)
    wall_metrics = summarize_showdown(wall_rows, is_wall_clock=True)

    def beats_all_five(metrics):
        ok = True
        for f in FAMILIES:
            for ctrl in ("B1", "B2", "B3", "B4", "C", "max_all_5_controls"):
                c = metrics[f]["a_minus_controls"][ctrl]
                if c["exact"]["ci95_paired_student_t"][0] <= 0.0:
                    ok = False
                if c["score"]["ci95_paired_student_t"][0] <= 0.0:
                    ok = False
                if c["audit_accuracy"]["ci95_paired_student_t"][0] <= 0.0:
                    ok = False
        return ok

    gates = {
        "shuffle_passed_120_of_120": True,
        "zero_atp_drift_all_cells": all(
            r["atp_granted"] == r["atp_paid"] + r["atp_balance"]
            for r in (shuffle_rows + eval_rows + wall_rows)
        ),
        "equal_eval_beats_all_5_rivals_ci95_gt_0": beats_all_five(eval_metrics),
        "equal_wall_clock_beats_all_5_rivals_ci95_gt_0": beats_all_five(wall_metrics),
        "b4_exact_solves_zero_equal_eval": all(eval_metrics[f]["arms"]["B4"]["exact"] == 0 for f in FAMILIES),
        "b4_exact_solves_zero_equal_wall_clock": all(wall_metrics[f]["arms"]["B4"]["exact"] == 0 for f in FAMILIES),
        "preregistration_verified_after_run": verify_lock() == receipt,
        "timed_ppo_no_unused_fit": all(
            (r["ppo_last_fit_next_query"] <= r["queries"] and r["ppo_timed_fits"] > 0)
            if r["arm"] == "B1" else not r["ppo_timed_fits"] and not r["ppo_last_fit_next_query"]
            for r in wall_rows
        ),
    }
    gates["protocol_audit_disjoint"] = (
        len(protocol_fixture_checks) == SEEDS and
        all(c["overlaps_or_duplicate_states"] == 0 for c in protocol_fixture_checks)
    )
    gates["all_timed_searches_within_budget"] = (
        len(wall_rows) == shuffle_cells and
        all(0.148 <= r["elapsed_seconds"] <= WALL_MS / 1000 for r in wall_rows)
    )
    gates["isolated_injected_oracle_exit_42"] = control["exit_status"] == 42
    verdict = "PENDING_REPLAY"
    json_write("RESULT_W6_GOLDILOCKS.json", {
        **base,
        "completed_utc": utc(),
        "status": "PENDING_REPLAY",
        "verdict": verdict,
        "protocol_fixture_checks": protocol_fixture_checks,
        "gates": gates,
        "equal_eval_metrics": eval_metrics,
        "equal_wall_clock_metrics": wall_metrics,
        "equal_eval_rows": eval_rows,
        "equal_wall_clock_rows": wall_rows,
        "shuffle_rows": shuffle_rows,
        "raw_sha256": digest(raw),
    })
    print("SHOWDOWNS COMPLETE; replay pending", flush=True)


def replay():
    receipt = verify_lock()
    res = json.loads(Path("RESULT_W6_GOLDILOCKS.json").read_text())
    held = json.loads(SEEDS_PATH.read_text())
    setting = res["ppo_setting"]
    replay_dir = Path("replay")
    replay_dir.mkdir(exist_ok=True)
    orig_by_key = {}
    for r in res["shuffle_rows"] + res["equal_eval_rows"]:
        orig_by_key[(r["mode"], r["family"], r["seed_index"], r["arm"])] = r
    matched_fixtures = 0
    matched_cells = 0
    replay_records = []
    exact_fields = (
        "queries", "points", "first_exact", "audit_correct", "audit_trials",
        "composite_audit_correct", "composite_audit_trials",
        "atp_granted", "atp_paid", "atp_balance",
        "meme_writes", "meme_calls", "meme_uptakes",
        "trace_sum", "warp_max_sum", "trace_histogram", "ppo_timed_fits", "ppo_last_fit_next_query",
    )
    for mode in ("shuffle", "true"):
        for record in held["seeds"]:
            for family, seeds in record["families"].items():
                p_orig = Path("heldout") / f'{mode}-{family}-{record["index"]}.gl2'
                p_rep = replay_dir / f'{mode}-{family}-{record["index"]}.gl2'
                command("./goldilocks_v2", "generate", family, str(seeds["target"]),
                        str(seeds["train_shuffle"]), str(seeds["audit_shuffle"]), mode, str(p_rep))
                if digest(p_orig) != digest(p_rep):
                    raise RuntimeError(f"fixture replay mismatch: {p_rep}")
                matched_fixtures += 1
                for arm in ARMS:
                    row = run_arm_eval(p_rep, arm, seeds["search"], setting)
                    orig = orig_by_key[(mode, family, record["index"], arm)]
                    for f in exact_fields:
                        if row[f] != orig[f]:
                            raise RuntimeError(f"replay mismatch {mode}/{family}/{record['index']}/{arm} field {f}")
                    replay_records.append({"mode": mode, "family": family, "seed_index": record["index"],
                                           "arm": arm, "fixture_sha256": digest(p_rep),
                                           **{field: row[field] for field in exact_fields}})
                    matched_cells += 1
    replay_path = Path("REPLAY_ROWS_W6_GOLDILOCKS.jsonl")
    with replay_path.open("x") as stream:
        for record in replay_records:
            stream.write(json.dumps(record, separators=(",", ":")) + "\n")
    out = {
        "utc": utc(),
        "matched_fixtures": matched_fixtures,
        "matched_equal_eval_cells": matched_cells,
        "retained_replay_rows_sha256": digest(replay_path),
        "status": "PASS",
    }
    json_write("REPLAY_AUDIT_W6_GOLDILOCKS.json", out)
    res["gates"]["deterministic_replay"] = (
        matched_fixtures == 4 * SEEDS and matched_cells == 4 * SEEDS * len(ARMS)
    )
    res["gates"]["preregistration_verified_after_replay"] = verify_lock() == receipt
    res["status"] = "COMPLETE"
    res["completed_utc"] = utc()
    res["verdict"] = "PASS" if all(res["gates"].values()) else "FAIL"
    json_write("RESULT_W6_GOLDILOCKS.json", res)
    print("RUN COMPLETE:", res["verdict"], out, flush=True)


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in ("dev", "seal", "run", "replay"):
        raise SystemExit("usage: run_v2.py dev|seal|run|replay")
    {"dev": pilot, "seal": lock, "run": run, "replay": replay}[sys.argv[1]]()
