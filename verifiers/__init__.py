"""Somerset Crucible — Hard-Fail Scientific Verification Harness."""

from .harness import (
    GateResult,
    audit_affine_ceiling_t_v2f,
    audit_conservation_and_determinism,
    audit_label_shuffle_gate,
    audit_sol_manifest_integrity,
    audit_zero_leak_split,
)

__all__ = [
    "GateResult",
    "audit_affine_ceiling_t_v2f",
    "audit_conservation_and_determinism",
    "audit_label_shuffle_gate",
    "audit_sol_manifest_integrity",
    "audit_zero_leak_split",
]
