#!/usr/bin/env python3
"""Run the actual perfect prediction injection at the binary audit boundary."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from run_v2 import MATERIAL, SHA_PATH, RECEIPT_PATH, digest, json_write

src = Path.cwd()
dst = src / "injected_negative_control"
dst.mkdir()
for name in (*MATERIAL, SHA_PATH, RECEIPT_PATH):
    shutil.copy2(src / name, dst / name)

env = {**os.environ, "OMP_NUM_THREADS": "1", "W6_GOLDILOCKS_INJECT_PERFECT_SHUFFLE": "1"}
with (dst / "RUN.log").open("w") as log:
    proc = subprocess.run([sys.executable, "run_v2.py", "run"], cwd=dst, env=env,
                          stdout=log, stderr=subprocess.STDOUT)
res = json.loads((dst / "RESULT_W6_GOLDILOCKS.json").read_text())
failures = res["shuffle"]["failures"]
true_fixtures = len(list((dst / "heldout").glob("true-*.gl2")))
if (proc.returncode != 42 or res["status"] != "BLOCKED_LEAK" or true_fixtures
        or len(failures) != 1 or failures[0]["audit_correct"] != 4096):
    raise RuntimeError("isolated perfect-oracle injection failed")
json_write("INJECTED_ORACLE_RECEIPT.json", {
    "provenance": "[Measured] binary predicted the audit truth in the injected cell",
    "manifest_sha256": digest(SHA_PATH),
    "raw_sha256": digest(dst / "HELDOUT_ROWS_W6_GOLDILOCKS.jsonl"),
    "exit_status": proc.returncode,
    "true_fixtures": true_fixtures,
    "injected_audit_correct": failures[0]["audit_correct"],
    "shuffled_cells": res["shuffle"]["cells"],
})
