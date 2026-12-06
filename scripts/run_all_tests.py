"""
End-to-end `make test` orchestrator for Somerset Crucible Open Core v1.

Runs all six stages sequentially with strict hard-fail assertions:
  1. C++17 Integer Island Colony (`somerset_colony --selftest`)
  2. World-Smith Gauge-Invariant Anti-Relabelling Suite (`200/200` disguises + 12 rungs)
  3. Hard-Fail Verification Harness (zero-leak, label-shuffle, affine ceiling, ATP, Sol manifest)
  4. Door #1 Organ Bridge & Belnap-4 Conflict Monitor
  5. Sol-locked upstream results (v1): W5-C2 100k replay + 5 gates, W4-M3 cv2-silicon timing recompute,
     W4-M3 S2 World-Smith receipt recompute + fresh 500-disguise / 180-control package campaign
  6. Retained Goldilocks, Stitch, silicon and sidetrack evidence
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import platform
import subprocess
import sys
import time


def main() -> int:
    ap = argparse.ArgumentParser(description="Run full Somerset Crucible end-to-end test suite")
    ap.add_argument("--root", default=".", help="Path to somerset_crucible root")
    ap.add_argument("--binary", default="build/somerset_colony", help="Path to compiled C++17 binary")
    args = ap.parse_args()

    root = Path(args.root).resolve()
    binary = Path(args.binary)
    if not binary.is_absolute():
        binary = (root / binary).resolve()

    sys.path.insert(0, str(root))

    from organ_bridge.test_organ_bridge import run_organ_bridge_suite
    from verify_evidence import verify_evidence
    from sol_locks import run_sol_locks_suite
    from verifiers.test_verifiers import run_verifiers_suite
    from worldsmith.test_worldsmith import run_worldsmith_suite

    t_start = time.perf_counter()

    print("[1/6] Running C++17 Integer Island Colony self-test (2,432-tile layout + Meme64 + 0 ATP drift)...")
    proc = subprocess.run([str(binary), "--selftest"], check=True, capture_output=True, text=True)
    colony_res = json.loads(proc.stdout)
    assert colony_res["status"] == "PASS", f"Colony self-test failed: {colony_res}"
    print(
        f"      PASS ({colony_res['gc_c2_layout']['wall_ms']} ms full 14,592-slot layout; "
        f"drift={colony_res['gc_c2_layout']['max_abs_atp_drift']}; "
        f"digest={colony_res['gc_c2_layout']['fnv1a64_digest']}; "
        f"memes={colony_res['island_evolution']['meme64_adopted']} adopted / "
        f"{colony_res['island_evolution']['meme64_reverted']} reverted)"
    )

    print("[2/6] Running World-Smith anti-relabelling suite (200/200 disguises + 12 curriculum rungs)...")
    ws_res = run_worldsmith_suite()
    assert ws_res["status"] == "PASS"
    print(
        f"      PASS ({ws_res['wall_ms']} ms; disguises={ws_res['disguises_rejected']} at 0.0 novelty; "
        f"rungs={ws_res['curriculum_rungs']}/12; max_null={ws_res['max_null_rate']:.4f})"
    )

    print("[3/6] Running Hard-Fail Verification Harness (zero-leak, shuffle, affine ceiling, ATP, Sol manifest)...")
    ver_res = run_verifiers_suite(root, colony_res)
    assert ver_res["status"] == "PASS"
    print(f"      PASS ({ver_res['wall_ms']} ms; gates={ver_res['gates_passed']})")

    print("[4/6] Running Door #1 Organ Bridge & Belnap-4 Conflict Monitor...")
    org_res = run_organ_bridge_suite(binary)
    assert org_res["status"] == "PASS"
    print(
        f"      PASS ({org_res['wall_ms']} ms; motifs={org_res['satisfiable_exact']} exact; "
        f"paradox_catch={org_res['paradox_catch']}; false_alarms={org_res['false_alarms']})"
    )

    print("[5/6] Running Sol-locked upstream results (W5-C2 100k replay, W4-M3 cv2-silicon, W4-M3 S2 World-Smith)...")
    sol_res = run_sol_locks_suite(root)
    assert sol_res["status"] == "PASS"
    c2 = sol_res["w5c2_100k_compositional_transfer"]
    cv = sol_res["w4m3_cv2_silicon_timing"]
    s2 = sol_res["w4m3_s2_worldsmith"]
    print(
        f"      PASS ({sol_res['wall_ms']} ms; locks={sol_res['locks_passed']})\n"
        f"      W5-C2: gates {c2['gates_passed']}; sealed whole-map {c2['sealed_whole_map_pct_100k']:.2f}% at 100k; "
        f"max naive {c2['max_naive_baseline_pct']:.3f}%; byte-exact replay={c2['replay_byte_exact_vs_registered_sha256']}\n"
        f"      cv2-silicon: {cv['headline_c2_vs_single_thread_x']}x vs single thread "
        f"(conservative {cv['conservative_c2_vs_fastest_measured_cpu_arm_x']}x vs fastest CPU arm); "
        f"{sum(a['timed_captures_byte_identical'] for a in cv['arms'].values())} captures byte-identical\n"
        f"      S2 World-Smith: upstream {s2['upstream_disguises_rejected']} + {s2['upstream_negative_controls_rejected']} controls; "
        f"package campaign {s2['package_campaign']['fresh_disguises_rejected']} fresh + "
        f"{s2['package_campaign']['negative_controls_rejected']} controls"
    )

    print("[6/6] Verifying retained campaign evidence...")
    evidence = verify_evidence(root)
    print("      PASS (silicon, Goldilocks, Stitch, sidetrack and failure receipts)")
    total_s = round(time.perf_counter() - t_start, 3)

    receipt = {
        "package": "somerset_crucible",
        "version": "v1",
        "status": "PASS",
        "platform": f"{platform.system()} {platform.machine()}",
        "python": platform.python_version(),
        "total_wall_s": total_s,
        "colony": colony_res,
        "worldsmith": ws_res,
        "verifiers": ver_res,
        "organ_bridge": org_res,
        "sol_locks": sol_res,
        "campaign_evidence": evidence,
    }

    receipts_dir = root / "build"
    receipts_dir.mkdir(parents=True, exist_ok=True)
    receipt_path = receipts_dir / "latest_test_receipt.json"
    receipt_path.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")

    print(f"\nALL 6 SUITES PASSED in {total_s:.3f} s.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
