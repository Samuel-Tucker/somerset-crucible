"""End-to-end verification suite for the Door #1 Organ Bridge & Belnap-4 Monitor."""

from __future__ import annotations

from pathlib import Path
import time

from .belnap import BelnapValue
from .bridge import OrganBridge, OrganSpec


def _tt_obs(width: int, fn) -> list[tuple[int, int]]:
    return [(x, int(fn(x)) & 1) for x in range(1 << width)]


def run_organ_bridge_suite(binary_path: str | Path) -> dict:
    t0 = time.perf_counter()
    bridge = OrganBridge(binary_path)

    # 1. Satisfiable nonlinear motifs (must solve exact & COMMIT with 0 ATP drift)
    satisfiable_specs = [
        OrganSpec(
            name="maj3_nonlinear",
            width=3,
            observations=_tt_obs(3, lambda x: int((x & 1) + ((x >> 1) & 1) + ((x >> 2) & 1) >= 2)),
            max_gates=5,
            budget=40000,
            seed=101,
        ),
        OrganSpec(
            name="mux3_ite",
            width=3,
            observations=_tt_obs(3, lambda x: ((x >> 1) & 1) if (x & 1) else ((x >> 2) & 1)),
            max_gates=5,
            budget=40000,
            seed=102,
        ),
        OrganSpec(
            name="parity3_xor",
            width=3,
            observations=_tt_obs(3, lambda x: (x.bit_count()) & 1),
            max_gates=4,
            budget=20000,
            seed=103,
        ),
        OrganSpec(
            name="carry_bit_2x2",
            width=4,
            observations=_tt_obs(4, lambda x: (((x & 3) + ((x >> 2) & 3)) >> 2) & 1),
            max_gates=7,
            budget=80000,
            seed=104,
        ),
    ]

    solved_rows = []
    exact_count = 0
    false_alarms = 0
    max_atp_drift = 0
    for spec in satisfiable_specs:
        rec = bridge.invoke(spec)
        max_atp_drift = max(max_atp_drift, abs(rec.atp_drift))
        if rec.decision.belnap == BelnapValue.BOTH:
            false_alarms += 1
        assert rec.exact and rec.verified_independently, f"Failed to solve {spec.name}"
        assert rec.decision.action == "COMMIT", f"Expected COMMIT for {spec.name}, got {rec.decision}"
        assert rec.atp_drift == 0, f"Non-zero ATP drift in {spec.name}: {rec.atp_drift}"
        exact_count += 1
        solved_rows.append({
            "name": spec.name,
            "width": spec.width,
            "exact": rec.exact,
            "evals": rec.evals,
            "atp_drift": rec.atp_drift,
            "action": rec.decision.action,
            "wall_ms": rec.wall_ms,
        })

    # 2. Contradictory Belnap BOTH specs (must catch 100% with 0 wasted search)
    paradox_specs = [
        OrganSpec(name="paradox_direct", width=3, observations=[(0, 1), (0, 0), (1, 1)]),
        OrganSpec(name="paradox_hidden", width=4, observations=_tt_obs(4, lambda x: x & 1) + [(7, 0)]),
        OrganSpec(name="paradox_multi", width=3, observations=[(2, 0), (5, 1), (2, 1), (5, 0)]),
    ]
    paradox_caught = 0
    for spec in paradox_specs:
        rec = bridge.invoke(spec)
        assert rec.decision.action == "ABORT_PARADOX"
        assert rec.decision.belnap == BelnapValue.BOTH
        assert rec.evals == 0
        paradox_caught += 1

    # 3. Under-constrained Belnap NEITHER spec (must request targeted distinguishing probe)
    partial_obs = [(x, ((x & 1) & ((x >> 1) & 1))) for x in range(6)]  # inputs 6, 7 missing
    partial_rec = bridge.invoke(OrganSpec(name="partial_and", width=3, observations=partial_obs, max_gates=4, budget=10000, seed=202))
    assert partial_rec.decision.action == "PROBE"
    assert partial_rec.decision.belnap == BelnapValue.NEITHER
    assert partial_rec.decision.probe_input == 6

    wall_ms = round((time.perf_counter() - t0) * 1000.0, 2)
    return {
        "status": "PASS",
        "satisfiable_exact": f"{exact_count}/{len(satisfiable_specs)}",
        "paradox_catch": f"{paradox_caught}/{len(paradox_specs)}",
        "false_alarms": f"{false_alarms}/{len(satisfiable_specs)}",
        "neither_probe_input": partial_rec.decision.probe_input,
        "max_atp_drift": max_atp_drift,
        "wall_ms": wall_ms,
        "motifs": solved_rows,
    }


if __name__ == "__main__":
    import json
    import sys
    bin_path = sys.argv[1] if len(sys.argv) > 1 else "build/somerset_colony"
    print(json.dumps(run_organ_bridge_suite(bin_path), indent=2))
