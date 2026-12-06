"""Recompute release claims from the retained receipts and fixtures."""
import hashlib
import json
import math
from collections import Counter
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.extend(str(ROOT / "experiments" / name) for name in ("goldilocks", "stitch", "sidetrack"))
from run_v2 import ARMS, FAMILIES, QUERIES, summarize_showdown, validate_row
from run_stitch import accuracy, diagnostics_ok, paired, rewrites_ok
from verifier import score


def load(path):
    return json.loads(path.read_bytes())


def rows(path):
    return [json.loads(line) for line in path.read_text().splitlines()]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def gold_key(row):
    return tuple(row[field] for field in ("mode", "family", "seed_index", "arm"))


def verify_goldilocks(path):
    result = load(path / "result.json")
    raw = path / "HELDOUT_ROWS_W6_GOLDILOCKS.jsonl"
    replay = path / "REPLAY_ROWS_W6_GOLDILOCKS.jsonl"
    assert sha(raw) == result["raw_sha256"]
    assert sha(replay) == load(path / "REPLAY_AUDIT_W6_GOLDILOCKS.json")["retained_replay_rows_sha256"]
    assert sha(path / "HELDOUT_SEEDS_W6_GOLDILOCKS.json") == result["heldout_sha256"]
    observed = rows(raw)
    frozen = {gold_key(row): row for row in observed if row["showdown"] == "equal_eval"}
    paired_keys = {(mode, family, seed, arm) for mode in ("true", "shuffle") for family in FAMILIES
                   for seed in range(10) for arm in ARMS}
    assert len(observed) == 360 and set(frozen) == paired_keys
    retained = {gold_key(row): row for row in rows(replay)}
    assert len(rows(replay)) == len(retained) == 240 and set(retained) == paired_keys
    for key, row in retained.items():
        assert all(value == frozen[key][field] for field, value in row.items())
    for row in observed:
        validate_row(row, QUERIES if row["showdown"] == "equal_eval" else None)
    shuffle = [row for row in observed if row["mode"] == "shuffle"]
    assert len(shuffle) == 120 and all(row["audit_correct"] < 614 for row in shuffle)
    negative = load(path / "INJECTED_ORACLE_RECEIPT.json")
    assert negative["exit_status"] == 42
    lower_bounds = []
    exact = Counter()
    for budget in ("equal_eval", "equal_wall_clock"):
        true = [row for row in observed if row["showdown"] == budget and row["mode"] == "true"]
        assert len(true) == 120
        if budget == "equal_wall_clock":
            assert all(0.148 <= row["elapsed_seconds"] <= 0.150 for row in true)
            assert all(0 < row["ppo_last_fit_next_query"] <= row["queries"]
                       and row["ppo_timed_fits"] > 0 for row in true if row["arm"] == "B1")
        for family in summarize_showdown(true, is_wall_clock=budget == "equal_wall_clock").values():
            exact.update({arm: metrics["exact"] for arm, metrics in family["arms"].items()})
            for comparison in family["a_minus_controls"].values():
                lower_bounds.extend(comparison[metric]["ci95_paired_student_t"][0]
                                    for metric in ("exact", "score", "audit_accuracy"))
    assert exact["A"] == 38 and all(exact[arm] == 0 for arm in ARMS[1:])
    assert len(lower_bounds) == 72 and min(lower_bounds) >= 0.275
    return {"exact_solves": dict(exact), "minimum_lower_bound_pp": 100 * min(lower_bounds),
            "positive_intervals": len(lower_bounds), "deterministic_rows_compared": len(retained)}


def verify_stitch(path):
    result = load(path / "result.json")
    cohort = load(path / "HELDOUT_SEEDS_W6_STITCH.json")
    assert sha(path / "HELDOUT_SEEDS_W6_STITCH.json") == result["cohort_sha256"]
    cells = {}
    for receipt in sorted((path / "cells").glob("*.json")):
        row = load(receipt)
        rom = bytes.fromhex(receipt.with_suffix(".rom.hex").read_text())
        assert len(rom) == row["library_bytes"] == 512
        assert hashlib.sha256(rom).hexdigest() == row["rom_sha256"]
        assert row["max_global_drift"] == row["max_tile_drift"] == row["rewrite_bit_diffs"] == 0
        assert row["rom_frozen_epoch_ns"] < row["heldout_first_epoch_ns"]
        assert rewrites_ok(row) and diagnostics_ok(row)
        cells[row["seed"], row["arm_id"], row["label_shuffle"]] = row
    seeds = cohort["confirmatory"]
    assert len(cells) == 38
    assert set(cells) == ({(s, a, False) for s in seeds for a in range(7)} |
                          {(s, 3, True) for s in cohort["shuffle"]})
    for seed in cohort["shuffle"]:
        assert all(accuracy(cells[seed, 3, True], phase) < .12 for phase in range(3))
    for phase, index in (("cold", 1), ("warm", 2)):
        for arm in (0, 1, 2, 4, 5, 6):
            contrast = paired([100 * (accuracy(cells[s, 3, False], index) -
                                      accuracy(cells[s, arm, False], index)) for s in seeds])
            assert contrast == result["paired_95ci"][phase][str(arm)]
            assert contrast["mean_pp"] >= 15 and contrast["ci95_pp"][0] > 0
    eligible = [w for s in seeds for w in cells[s, 3, False]["winners"][1]
                if w["sealed_correct"] >= 52 and w["causal_codons_sealed"] > 0]
    causal_ops = sum(w["causal_ops_sealed"] for w in eligible)
    causal_codons = sum(w["causal_codons_sealed"] for w in eligible)
    assert (causal_ops, causal_codons) == (170, 53)
    rewrites = sum(row["rewrite_checks"] for row in cells.values())
    assert rewrites == result["rewrites_checked"] == 34_507_625
    return {"roms_verified": len(cells), "rewrite_checks": rewrites,
            "causal_compression": causal_ops / causal_codons}


def verify_silicon(path):
    rung = load(path / "rung1/physical.json")
    dual = next(row for row in rung["runs"] if row["job"] == "thronglet-rung1-dualbank")
    speed = rung["ticks_per_run"] / dual["evolve_wall_s"]
    assert round(speed / 1e9, 3) == 2.248 and rung["organisms"] == 14_592
    assert dual["full_state_parity_words"] == 284_544 and dual["state_differences"] == 0
    cv2 = load(path / "crucible_v2/physical.json")
    total = sum(case["state_words"] for case in cv2["cases"])
    assert len(cv2["cases"]) == 19 and total == 7_762_944
    for case in cv2["cases"]:
        assert case["state_diffs"] == case["end_energy_drift"] == case["peak_phase_ledger_drift"] == 0
        assert case["reference_fnv1a64"] == case["actual_fnv1a64"]
    s5 = load(path / "s5/result.json")
    assert not s5["hardware_run"]
    for kernel in list(s5["kernels"].values()) + [s5["K2_genome_migration_option"]]:
        assert kernel["memory"]["max_total_bytes_including_gaps"] == 35_392 and kernel["DIV_SYMS"] == 0
    return {"rung1_ticks_per_second": speed, "cv2_matching_words": total, "s5_bytes_per_tile": 35_392}


def verify_sidetrack(path):
    fixtures = {case["id"]: case for case in load(path / "fixtures.json")}
    outcomes = rows(path / "native_rows.jsonl") + rows(path / "llm_rows.jsonl")
    assert len(outcomes) == len({(row["id"], row["arm"]) for row in outcomes}) == 80
    solves = Counter()
    for row in outcomes:
        case = fixtures[row["id"]]
        actual = score(case, row["candidate"]) if row["candidate"] is not None else None
        assert actual == row["score"] and row["full"] == case["full"]
        assert row["solved"] == (actual == case["full"])
        solves[row["arm"]] += row["solved"]
    assert solves == {"A": 16, "B": 0, "C": 0, "D": 17}
    fourth = rows(path / "diffusion_rows.jsonl")[3]
    assert fourth["round"] == 4 and len(fourth["matrix"]) == 16
    flips = [n for row in fourth["matrix"] for n in row]
    assert len(flips) == 256
    assert all(.45 <= n / fourth["pairs_per_input_bit"] <= .55 for n in flips)
    return {"exact_solves": dict(solves), "round_four_bit_pairs_in_band": len(flips)}


def verify_failures(path):
    data = load(path / "landscapes/result.json")
    gaps = {}
    for landscape in ("L2", "L3"):
        matrix = data["matrix"][landscape]
        gaps[landscape] = (max(matrix[arm]["solve_rate"] for arm in ("A1", "A2")) -
                           max(matrix[arm]["solve_rate"] for arm in ("B1", "B2", "B3", "C")))
    assert math.isclose(gaps["L2"], 80) and math.isclose(gaps["L3"], -60)
    imitation = load(path / "imitation/result.json")
    assert imitation["verdict"] == "KILL"
    for rows_by_arm in imitation["metrics"]["M1_heldout_solve_rate"].values():
        primary = [rows_by_arm["arms"][arm] for arm in ("A", "B1", "B2", "B3", "C")]
        assert all(row["solved"] == 0 for row in primary)
    return {"landscape_deltas_pp": gaps, "s9": imitation["verdict"]}


def verify_evidence(root):
    experiments = root / "experiments"
    return {"silicon": verify_silicon(root / "silicon"), "goldilocks": verify_goldilocks(experiments / "goldilocks"),
            "stitch": verify_stitch(experiments / "stitch"), "sidetrack": verify_sidetrack(experiments / "sidetrack"),
            "failure_map": verify_failures(experiments)}
