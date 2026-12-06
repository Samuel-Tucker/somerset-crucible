"""Rebuild synthetic fixtures and compare deterministic outputs."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

from verify_evidence import ROOT, gold_key, load, rows, sha


def run(*args, input=None):
    return subprocess.run(args, input=input, check=True, text=True, capture_output=True).stdout


def replay_goldilocks(full):
    path = ROOT / "experiments/goldilocks"
    executable = ROOT / "build/goldilocks"
    run(executable, "self-test")
    cohort = load(path / "HELDOUT_SEEDS_W6_GOLDILOCKS.json")
    setting = load(path / "result.json")["ppo_setting"]
    frozen = {gold_key(row): row for row in rows(path / "REPLAY_ROWS_W6_GOLDILOCKS.jsonl")}
    fixtures = cells = 0
    with tempfile.TemporaryDirectory() as temp:
        fixture = Path(temp) / "fixture.gl2"
        for seed in cohort["seeds"]:
            index = seed["index"]
            for family, random_seeds in seed["families"].items():
                for mode in ("true", "shuffle"):
                    run(executable, "generate", family, str(random_seeds["target"]), str(random_seeds["train_shuffle"]),
                        str(random_seeds["audit_shuffle"]), mode, fixture)
                    arms = ("A", "B1", "B2", "B3", "B4", "C") if full else ("A",)
                    assert sha(fixture) == frozen[mode, family, index, "A"]["fixture_sha256"]
                    fixtures += 1
                    if not full and index != 0:
                        continue
                    for arm in arms:
                        expected = frozen[mode, family, index, arm]
                        actual = json.loads(run(executable, "solve", fixture, arm, str(random_seeds["search"]),
                                                str(expected["queries"]), str(setting)))
                        assert all(expected[key] == value for key, value in actual.items() if key in expected)
                        assert set(expected) - set(actual) == {"mode", "family", "seed_index", "arm", "fixture_sha256"}
                        cells += 1
    print(f"Goldilocks native replay passed ({fixtures} fixtures, {cells} solver cells)")


def replay_sidetrack():
    path = ROOT / "experiments/sidetrack"
    diffusion = [json.loads(line) for line in run(ROOT / "build/diffusion").splitlines()]
    assert diffusion == rows(path / "diffusion_rows.jsonl")
    expected = {(row["id"], row["arm"]): row for row in rows(path / "native_rows.jsonl")}
    actual = [json.loads(line) for line in run(ROOT / "build/sidetrack",
                                              input=(path / "native-fixtures.txt").read_text()).splitlines()]
    assert len(actual) == len(expected) == 40
    for row in actual:
        reference = expected.pop((row["id"], row["arm"]))
        assert {k: v for k, v in row.items() if k != "wall_s"} == {
            k: v for k, v in reference.items() if k != "wall_s"}
    assert not expected
    print("Sidetrack native replay passed (40 solver cells and all four diffusion rounds)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--full-goldilocks", action="store_true", help="rerun all 240 equal-query cells")
    args = parser.parse_args()
    replay_goldilocks(args.full_goldilocks)
    replay_sidetrack()
