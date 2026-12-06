import json
import re
from pathlib import Path

expected = ("bounded_index", "random_codon", "mutate_genome_arm", "crossover_genomes", "step_generation", "step_kirby_bottleneck")
functions = {}
current = ""
for line in Path("stitch_w6_asm.s").read_text().splitlines():
    if re.match(r"^__\w+:", line):
        current = next((name for name in expected if re.match(r"^__ZN4w4a1L\d+" + name + r"E", line)), "")
        if current:
            functions[current] = {"symbol": line.split(":")[0], "division_instructions": []}
    if current and re.match(r"^\s*(u|s)div\s", line):
        functions[current]["division_instructions"].append(line.strip())
assert set(functions) == set(expected)
assert all(not v["division_instructions"] for v in functions.values())
Path("ISA_RECEIPT.json").write_text(json.dumps({
    "scope": "ARM64 clang++ -std=c++17 -O3 -fno-inline -S, named functions, no GC-C2 ISA claim",
    "all_checked_routines_division_free": True,
    "functions": functions,
}, indent=2) + "\n")
