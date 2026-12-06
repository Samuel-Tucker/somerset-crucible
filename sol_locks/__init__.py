"""Somerset Crucible v1: Sol-locked upstream results, replayed or recomputed from raw receipts inside `make test`.

- `w5c2`        W5-C2 100k-generation compositional transfer: re-score the frozen traces byte for byte, re-apply the
                5 registered gates.
- `cv2_silicon` W4-M3 sealed GC-C2 vs CPU timing: recompute medians, order-statistic intervals and speed ratios from
                the 40 timed samples, check 0-drift state parity.
- `s2`          W4-M3 S2 World-Smith qualification: recompute 500/500 and the exact seed bootstrap from the receipt,
                then run a fresh 500-disguise + 180-control campaign through this package's own World-Smith.
"""

from .test_sol_locks import run_sol_locks_suite

__all__ = ["run_sol_locks_suite"]
