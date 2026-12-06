"""Run all five hard-fail scientific verification gates and negative controls."""

from __future__ import annotations

from pathlib import Path
import time

from .harness import (
    audit_affine_ceiling_t_v2f,
    audit_conservation_and_determinism,
    audit_label_shuffle_gate,
    audit_sol_manifest_integrity,
    audit_zero_leak_split,
)


def run_verifiers_suite(repo_root: str | Path, colony_payload: dict) -> dict:
    t0 = time.perf_counter()
    root = Path(repo_root)
    gates = [
        audit_zero_leak_split(colony_payload),
        audit_label_shuffle_gate(),
        audit_affine_ceiling_t_v2f(),
        audit_conservation_and_determinism(colony_payload),
        audit_sol_manifest_integrity(root),
    ]
    all_pass = all(g.passed for g in gates)
    for g in gates:
        assert g.passed, f"Hard-fail verifier gate failed: {g.name} -> {g.detail}"

    wall_ms = round((time.perf_counter() - t0) * 1000.0, 2)
    return {
        "status": "PASS" if all_pass else "FAIL",
        "gates_passed": f"{sum(1 for g in gates if g.passed)}/{len(gates)}",
        "wall_ms": wall_ms,
        "gates": {g.name: {"passed": g.passed, **g.detail} for g in gates},
    }
