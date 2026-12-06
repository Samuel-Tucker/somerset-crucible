"""
4-valued Belnap epistemic logic (NEITHER, TRUE, FALSE, BOTH) and conflict monitor.

Used by Door #1 (Alien Subconscious Organ) to separate:
  - TRUE / FALSE : unambiguous evidence -> commit motif directly
  - NEITHER      : under-constrained ambiguity -> emit targeted distinguishing probe
  - BOTH         : contradictory / paradoxical specification -> hard-stop & escalate
"""

from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum


class BelnapValue(IntEnum):
    NEITHER = 0  # 00: no evidence either way (under-constrained)
    TRUE = 1     # 01: confirmed positive evidence only
    FALSE = 2    # 10: confirmed negative evidence only
    BOTH = 3     # 11: contradictory evidence (paradox / over-constrained)


def combine_evidence(told_true: bool, told_false: bool) -> BelnapValue:
    """Map independent positive/negative evidence bits into Belnap-4."""
    return BelnapValue((1 if told_true else 0) | (2 if told_false else 0))


def belnap_join(a: BelnapValue, b: BelnapValue) -> BelnapValue:
    """Information-order join (k-lattice): accumulating evidence can reveal BOTH."""
    return BelnapValue(int(a) | int(b))


@dataclass(frozen=True)
class ConflictReport:
    status: BelnapValue
    contradicted_inputs: tuple[int, ...]
    unobserved_inputs: tuple[int, ...]
    observed_mask: int
    canonical_target: int
    distinguishing_probe: int | None


def detect_constraint_conflicts(
    width: int,
    observations: list[tuple[int, int]],
) -> ConflictReport:
    """
    Inspect discrete (input -> output_bit) constraints in Belnap-4.

    - Any input constrained to BOTH 0 and 1 yields BelnapValue.BOTH (paradox).
    - If consistent and every input in 0..(2^width - 1) is pinned -> BelnapValue.TRUE.
    - If consistent but some inputs remain unpinned -> BelnapValue.NEITHER + a probe input.
    """
    n_rows = 1 << width
    per_input = [BelnapValue.NEITHER] * n_rows
    for x, y in observations:
        if not (0 <= x < n_rows) or y not in (0, 1):
            raise ValueError(f"Observation out of bounds: ({x}, {y})")
        ev = BelnapValue.TRUE if y == 1 else BelnapValue.FALSE
        per_input[x] = belnap_join(per_input[x], ev)

    contradicted = tuple(i for i, v in enumerate(per_input) if v == BelnapValue.BOTH)
    unobserved = tuple(i for i, v in enumerate(per_input) if v == BelnapValue.NEITHER)

    observed_mask = 0
    canonical_target = 0
    for i, v in enumerate(per_input):
        if v in (BelnapValue.TRUE, BelnapValue.FALSE):
            observed_mask |= 1 << i
            if v == BelnapValue.TRUE:
                canonical_target |= 1 << i

    if contradicted:
        return ConflictReport(
            status=BelnapValue.BOTH,
            contradicted_inputs=contradicted,
            unobserved_inputs=unobserved,
            observed_mask=observed_mask,
            canonical_target=canonical_target,
            distinguishing_probe=None,
        )
    if unobserved:
        return ConflictReport(
            status=BelnapValue.NEITHER,
            contradicted_inputs=(),
            unobserved_inputs=unobserved,
            observed_mask=observed_mask,
            canonical_target=canonical_target,
            distinguishing_probe=unobserved[0],
        )
    return ConflictReport(
        status=BelnapValue.TRUE,
        contradicted_inputs=(),
        unobserved_inputs=(),
        observed_mask=observed_mask,
        canonical_target=canonical_target,
        distinguishing_probe=None,
    )


@dataclass(frozen=True)
class EpistemicDecision:
    action: str   # "COMMIT" | "PROBE" | "ABORT_PARADOX"
    belnap: BelnapValue
    reason: str
    probe_input: int | None = None


def route_epistemic_action(report: ConflictReport, exact_match: bool) -> EpistemicDecision:
    """Map a Belnap-4 conflict report + organ solve status to a safe host action."""
    if report.status == BelnapValue.BOTH:
        return EpistemicDecision(
            action="ABORT_PARADOX",
            belnap=BelnapValue.BOTH,
            reason=f"Contradictory constraints on inputs {list(report.contradicted_inputs)}",
        )
    if report.status == BelnapValue.NEITHER:
        return EpistemicDecision(
            action="PROBE",
            belnap=BelnapValue.NEITHER,
            reason=f"{len(report.unobserved_inputs)} unobserved input(s); probe before commit",
            probe_input=report.distinguishing_probe,
        )
    if exact_match:
        return EpistemicDecision(
            action="COMMIT",
            belnap=BelnapValue.TRUE,
            reason="Exact discrete motif verified across all inputs with zero paradoxes",
        )
    return EpistemicDecision(
        action="PROBE",
        belnap=BelnapValue.FALSE,
        reason="Consistent specification not yet solved within current evaluation budget",
    )
