"""Stage 5 of `make test`: Sol-locked upstream results, replayed or recomputed from raw receipts (hard-fail)."""

from __future__ import annotations

import hashlib
import itertools
import json
import math
from pathlib import Path
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

from .s2_campaign import run_campaign


def _sha(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def _load(root: Path, name: str) -> dict:
    return json.loads((root / "sol_locks" / "data" / name).read_text(encoding="utf-8"))


def _score(bundle: Path) -> bytes:
    return subprocess.run([sys.executable, "-B", "score.py"], cwd=bundle, check=True, capture_output=True,
                          timeout=300).stdout


def _close(a, b, tol=1e-9) -> bool:
    if isinstance(a, dict):
        return isinstance(b, dict) and a.keys() == b.keys() and all(_close(a[k], b[k], tol) for k in a)
    if isinstance(a, list):
        return isinstance(b, list) and len(a) == len(b) and all(_close(x, y, tol) for x, y in zip(a, b))
    if isinstance(a, float) or isinstance(b, float):
        return isinstance(b, (int, float)) and math.isclose(a, b, rel_tol=tol, abs_tol=tol)
    return a == b


def w5c2_gates(e: dict, sol_verdict: str) -> dict:
    ko, adv = e["knockout"]["full"], e["knockout_paired_advantage"]
    g1 = (ko["mean"]["mean"] > 8 and ko["topQ"]["mean"] > 16
          and all(adv[c][m]["lower95"] > 0 for c in ("static", "neutral") for m in ("mean", "topQ")))
    g2 = all(x["lower95"] > 0 for x in e["rating_differences"]) and all(x["lower95"] > 0 for x in e["direct_edges"]) \
        and len(e["rating_differences"]) == len(e["direct_edges"]) == 3
    g3 = len(e["activity"]) == 2 and all(w["lower95"] > 0 for w in e["activity"])
    gains = [e["transfer_gain_pp"][k][m] for k in ("1_full", "0_full", "4_static") for m in ("byte", "whole")]
    g4 = (all(g["mean"] >= 15 and g["lower95"] > 0 for g in gains)
          and e["sealed_percent"]["4_full"]["whole"]["mean"] >= 50
          and all(v < 5 for v in e["naive_baselines_exact_byte_pct"].values())
          and not e["label_shuffle_hard_fail"])
    ledgers = [arm for r in e["seeds"] for arm in r["ledger"].values()]
    g5 = (e["max_drift"] == 0 and e["max_shuffled_fraction"] < 0.01 and not e["label_shuffle_hard_fail"]
          and len(ledgers) == 3 * len(e["seeds"])
          and all(a["max_drift"] == 0 and a["ATP_transferred"] > 0 and a["checks"] == 100000 for a in ledgers)
          and e["gate5_physical_portion"] is True and sol_verdict == "PASS")
    assert e["empirical_gate_1_to_4"] == [g1, g2, g3, g4], "scorer's own gate flags disagree with the recomputation"
    return {"G1_active_complexity": g1, "G2_cross_epoch_elo": g2, "G3_activity": g3,
            "G4_shortcut_free_sealed_transfer": g4, "G5_atp_shuffle_sol": g5}


def run_w5c2(root: Path) -> dict:
    t0 = time.perf_counter()
    reg = _load(root, "w5c2_registered.json")
    with tempfile.TemporaryDirectory() as td:
        bundle = root / "sol_locks" / "data" / "w5c2_replay"
        checked = 0
        for name, digest in reg["upstream_file_sha256"].items():
            p = bundle / name
            if p.exists():
                assert _sha(p) == digest, f"upstream hash mismatch: {name}"
                checked += 1
        needed = 2 * len(reg["seeds"]) + 2  # train_*, obs_*, baselines_w5.json, preregistration_w5c2.md
        assert checked == needed, f"verified {checked} upstream files, expected {needed}"
        assert (bundle / "preregistration_w5c2.sha256").read_text().split()[0] == reg["protocol_sha256"]
        assert (bundle / "bank.commit").read_text().split()[0] == reg["bank_commit_sha256"]

        registered = bundle / "empirical.json"
        assert _sha(registered) == reg["empirical_json_sha256"], "registered empirical.json hash mismatch"
        out = _score(bundle)
        byte_exact = out == registered.read_bytes()
        emp = json.loads(out)
        if not byte_exact:  # another Python's float path may move a last digit; every number must still agree
            assert _close(emp, json.loads(registered.read_text()), 1e-9), "replay differs from the registered result"
        assert emp["protocol_sha256"] == reg["protocol_sha256"] and emp["seeds_registered"] == reg["seeds"]
        assert [r["seed"] for r in emp["seeds"]] == reg["seeds"]
        gates = w5c2_gates(emp, reg["sol"]["verdict"])
        assert all(gates.values()), f"W5-C2 gate recomputation failed: {gates}"

        # negative control: one flipped byte in one frozen trace must hard-fail the hash chain and the replay
        tampered = Path(td) / "tampered"
        shutil.copytree(bundle, tampered)
        tp = tampered / "train_62501.txt"
        raw = bytearray(tp.read_bytes())
        i = raw.index(b"\nA ") + 3
        raw[i] = ord("9") if raw[i] != ord("9") else ord("8")
        tp.write_bytes(bytes(raw))
        hash_caught = _sha(tp) != reg["upstream_file_sha256"]["train_62501.txt"]
        try:
            replay_caught = hashlib.sha256(_score(tampered)).hexdigest() != reg["empirical_json_sha256"]
        except subprocess.CalledProcessError:
            replay_caught = True  # the scorer's own consistency checks refused the corrupted trace
        assert hash_caught and replay_caught, "1-byte trace tamper was not detected"
    fk = emp["sealed_percent"]
    return {
        "status": "PASS",
        "claim": reg["claim"],
        "seeds": f"{len(reg['seeds'])} ({reg['seeds'][0]}-{reg['seeds'][-1]})",
        "upstream_hashes_verified": checked,
        "replay_byte_exact_vs_registered_sha256": byte_exact,
        "gates": gates,
        "gates_passed": f"{sum(gates.values())}/5",
        "sealed_whole_map_pct_100k": fk["4_full"]["whole"]["mean"],
        "sealed_exact_byte_pct_100k": fk["4_full"]["byte"]["mean"],
        "sealed_whole_map_pct_by_epoch": [round(fk[f"{k}_full"]["whole"]["mean"], 3) for k in range(5)],
        "max_naive_baseline_pct": emp["max_naive_baseline_pct"],
        "max_shuffled_cell_pct": round(100 * emp["max_shuffled_fraction"], 4),
        "elo_fitted_steps": [round(x["mean"], 2) for x in emp["rating_differences"]],
        "elo_fitted_steps_lower95": [round(x["lower95"], 2) for x in emp["rating_differences"]],
        "elo_direct_steps_lower95": [round(x["lower95"], 2) for x in emp["direct_edges"]],
        "l_eff_full_mean_topq": [emp["knockout"]["full"]["mean"]["mean"], emp["knockout"]["full"]["topQ"]["mean"]],
        "max_atp_drift": emp["max_drift"],
        "tamper_control_hard_failed": True,
        "sol_verdict": reg["sol"]["verdict"],
        "sol_audit_sha256_prefix": reg["sol"]["audit_text_sha256"][:16],
        "wall_ms": round((time.perf_counter() - t0) * 1000.0, 2),
    }


def _os_ci(xs: list[float]) -> list[float]:
    s = sorted(xs)
    assert len(s) == 10
    return [s[1], s[8]]


def _arm(block: dict) -> dict:
    t = block["timed"]
    single = {x["pair"]: x["wall_s"] for x in t if x["arm"] == "single"}
    omp = {x["pair"]: x["wall_s"] for x in t if x["arm"] == "omp16"}
    assert len(single) == len(omp) == 10 and single.keys() == omp.keys()
    ratios = [single[k] / omp[k] for k in sorted(single)]
    return {"single_wall_median": statistics.median(single.values()), "single_wall_ci": _os_ci(list(single.values())),
            "omp_wall_median": statistics.median(omp.values()), "omp_wall_ci": _os_ci(list(omp.values())),
            "omp_over_single_median": statistics.median(ratios), "omp_over_single_ci": _os_ci(ratios)}


def run_cv2_silicon(root: Path) -> dict:
    t0 = time.perf_counter()
    d = _load(root, "w4m3_cv2_silicon.json")
    phys = d["physical_seconds"]
    out = {}
    for name in ("primary", "followup_island_tasks"):
        blk = d[name]
        for x in blk["timed"]:  # state parity: every timed capture byte-identical to the physical blob, 0 drift
            assert x["mismatched_words"] == 0 and x["compared_words"] == d["words_per_run"]
            assert x["fnv1a64"] == d["fnv1a64"] and x["energy_start"] == x["energy_end"] == d["energy"]
            assert x["phase_a_drift"] == 0 and x["phase_b_drift"] == 0
        a = _arm(blk)
        a["single_speedup_median"] = a["single_wall_median"] / phys
        a["single_speedup_ci"] = [v / phys for v in a["single_wall_ci"]]
        a["omp_speedup_median"] = a["omp_wall_median"] / phys
        a["omp_speedup_ci"] = [v / phys for v in a["omp_wall_ci"]]
        reg = blk["registered"]
        bad = [k for k in reg if not _close(reg[k], a[k], 1e-9)]
        assert not bad, f"{name}: recomputed values differ from the Sol-audited receipt: {bad}"
        best_cpu = min(a["single_wall_median"], a["omp_wall_median"])
        out[name] = {
            "single_thread_wall_s": round(a["single_wall_median"], 6),
            "c2_vs_single_thread_x": round(a["single_speedup_median"], 3),
            "c2_vs_single_thread_ci_x": [round(v, 3) for v in a["single_speedup_ci"]],
            "omp16_wall_s": round(a["omp_wall_median"], 6),
            "c2_vs_omp16_x": round(a["omp_speedup_median"], 3),
            "omp16_over_single_paired_x": round(a["omp_over_single_median"], 3),
            "omp16_over_single_ci_x": [round(v, 3) for v in a["omp_over_single_ci"]],
            "c2_vs_fastest_cpu_arm_x": round(best_cpu / phys, 3),
            "timed_captures_byte_identical": len(blk["timed"]),
        }
    conservative = min(v["c2_vs_fastest_cpu_arm_x"] for v in out.values())
    return {
        "status": "PASS",
        "claim": d["claim"],
        "physical_seconds": phys,
        "physical_n": d["physical_n"],
        "headline_c2_vs_single_thread_x": out["primary"]["c2_vs_single_thread_x"],
        "conservative_c2_vs_fastest_measured_cpu_arm_x": conservative,
        "arms": out,
        "words_per_capture": d["words_per_run"],
        "fnv1a64": d["fnv1a64"],
        "sol_verdict": d["sol"]["verdict"],
        "sol_audit_sha256_prefix": d["sol"]["audit_text_sha256"][:16],
        "wall_ms": round((time.perf_counter() - t0) * 1000.0, 2),
    }


def run_s2(root: Path) -> dict:
    t0 = time.perf_counter()
    d = _load(root, "w4m3_s2_worldsmith.json")
    seeds = d["seeds"]
    attacks = sum(s["attacks"] for s in seeds)
    rej = sum(s["rejected_at_zero_novelty"] for s in seeds)
    inv = sum(s["invalid_certificates_rejected"] for s in seeds)
    inv_n = sum(s["invalid_certificates"] for s in seeds)
    eps = sum(s["episodes"] for s in seeds)
    assert attacks == rej == d["attacks_tested"] == d["rejected_at_zero_novelty"] == 500
    assert inv == inv_n == d["negative_controls_rejected"] == 180
    assert eps == d["episodes_verified"] == 1920 and all(s["episode_drift"] == 0 for s in seeds)
    assert d["witness_correct"] == d["witness_decisions"] == 385024
    rates = [s["rejected_at_zero_novelty"] / s["attacks"] for s in seeds]
    boots = sorted(sum(c) / len(c) for c in itertools.product(rates, repeat=len(rates)))
    n = len(boots)
    ci = [boots[math.ceil(0.025 * n) - 1], boots[math.ceil(0.975 * n) - 1]]
    assert n == d["seed_bootstrap_exact_resamples"] == 3125 and ci == d["seed_bootstrap_ci"]
    binom_lo = 0.025 ** (1 / attacks)
    assert math.isclose(binom_lo, d["binomial_iid_reference_ci"][0], rel_tol=1e-12)
    camp = run_campaign([int(s["seed"]) for s in seeds])
    assert camp["status"] == "PASS", f"package-level S2 campaign failed: {camp}"
    return {
        "status": "PASS",
        "claim": d["claim"],
        "upstream_disguises_rejected": f"{rej}/{attacks}",
        "upstream_negative_controls_rejected": f"{inv}/{inv_n}",
        "upstream_witness_decisions": f"{d['witness_correct']:,}/{d['witness_decisions']:,}",
        "upstream_episodes_zero_drift": eps,
        "seed_bootstrap_ci_recomputed": ci,
        "binomial_iid_lower_recomputed": round(binom_lo, 6),
        "package_campaign": camp,
        "sol_verdict": d["sol"]["verdict"],
        "sol_audit_sha256_prefix": d["sol"]["audit_text_sha256"][:16],
        "wall_ms": round((time.perf_counter() - t0) * 1000.0, 2),
    }


def run_sol_locks_suite(repo_root: str | Path) -> dict:
    root = Path(repo_root)
    t0 = time.perf_counter()
    res = {"w5c2_100k_compositional_transfer": run_w5c2(root),
           "w4m3_cv2_silicon_timing": run_cv2_silicon(root),
           "w4m3_s2_worldsmith": run_s2(root)}
    assert all(v["status"] == "PASS" and v["sol_verdict"] == "PASS" for v in res.values())
    return {"status": "PASS", "locks_passed": f"{len(res)}/{len(res)}",
            "wall_ms": round((time.perf_counter() - t0) * 1000.0, 2), **res}
