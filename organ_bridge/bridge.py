"""
Door #1 Callable Discrete-Motif Organ Interface.

Provides a clean, zero-dependency bridge between a high-level host (such as an LLM
or symbolic planner) and the compiled C++17 integer colony organ (`somerset_colony`):
  1. Validates incoming discrete motif specifications in Belnap-4 before spending search budget.
  2. Immediately catches contradictory (BOTH) paradoxes with zero wasted search.
  3. Invokes `somerset_colony --organ-solve` under a strict integer evaluation budget.
  4. Independently re-evaluates every returned gate circuit in Python to verify exactness
     (never trusts a solver's self-reported score without independent check).
"""

from __future__ import annotations

from dataclasses import dataclass
import json
from pathlib import Path
import subprocess

from .belnap import (
    BelnapValue,
    ConflictReport,
    EpistemicDecision,
    detect_constraint_conflicts,
    route_epistemic_action,
)


@dataclass(frozen=True)
class OrganSpec:
    name: str
    width: int
    observations: list[tuple[int, int]]
    max_gates: int = 6
    budget: int = 40000
    seed: int = 20261206


@dataclass(frozen=True)
class MotifReceipt:
    spec_name: str
    decision: EpistemicDecision
    conflict_report: ConflictReport
    exact: bool
    verified_independently: bool
    evals: int
    atp_drift: int
    wall_ms: float
    gates: tuple[dict, ...]


def evaluate_gates_python(width: int, gates: list[dict], x: int) -> int:
    """Independent reference evaluator for a discrete Boolean gate motif."""
    wires = [(x >> i) & 1 for i in range(width)]
    for g in gates:
        a = wires[g["a"]]
        b = wires[g["b"]]
        op = g["op"]
        if op == "NAND":
            r = 1 - (a & b)
        elif op == "XOR":
            r = a ^ b
        elif op == "AND":
            r = a & b
        elif op == "OR":
            r = a | b
        elif op == "NOR":
            r = 1 - (a | b)
        else:
            raise ValueError(f"Unknown gate op: {op}")
        wires.append(r)
    return wires[-1]


class OrganBridge:
    """Callable Door #1 bridge into the compiled C++17 discrete-motif organ."""

    def __init__(self, binary_path: str | Path):
        self.binary_path = Path(binary_path)
        if not self.binary_path.exists():
            raise FileNotFoundError(f"Colony organ binary not found: {self.binary_path}")

    def invoke(self, spec: OrganSpec) -> MotifReceipt:
        report = detect_constraint_conflicts(spec.width, spec.observations)

        # Short-circuit contradictory (Belnap BOTH) specs immediately
        if report.status == BelnapValue.BOTH:
            decision = route_epistemic_action(report, exact_match=False)
            return MotifReceipt(
                spec_name=spec.name,
                decision=decision,
                conflict_report=report,
                exact=False,
                verified_independently=True,
                evals=0,
                atp_drift=0,
                wall_ms=0.0,
                gates=(),
            )

        cmd = [
            str(self.binary_path),
            "--organ-solve",
            "--width", str(spec.width),
            "--target", hex(report.canonical_target),
            "--mask", hex(report.observed_mask),
            "--max-gates", str(spec.max_gates),
            "--budget", str(spec.budget),
            "--seed", str(spec.seed),
        ]
        proc = subprocess.run(cmd, check=True, capture_output=True, text=True)
        payload = json.loads(proc.stdout)

        gates = payload["gates"]
        # Independent truth-table verification on all observed rows
        verified = True
        for x, y in spec.observations:
            if evaluate_gates_python(spec.width, gates, x) != y:
                verified = False
                break

        exact = bool(payload["exact"]) and verified
        decision = route_epistemic_action(report, exact_match=exact)

        return MotifReceipt(
            spec_name=spec.name,
            decision=decision,
            conflict_report=report,
            exact=exact,
            verified_independently=verified,
            evals=int(payload["evals"]),
            atp_drift=int(payload["atp_drift"]),
            wall_ms=float(payload["wall_ms"]),
            gates=tuple(gates),
        )
