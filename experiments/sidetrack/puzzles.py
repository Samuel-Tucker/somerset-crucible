"""Public fixture generation. The solver interface takes only the resulting fixtures."""
import itertools
import json
import random
import secrets
import sys
from pathlib import Path

N = 28
CLAUSES = 120
MAX_GATES = 9


def sat(seed):
    rng = random.Random(seed)
    variables = list(range(1, N + 1))
    rng.shuffle(variables)
    blocks = [variables[i:i + 7] for i in range(0, N, 7)]
    planted = {i: rng.randrange(2) for i in variables}
    decoy = {i: 1 - b for i, b in planted.items()}
    clauses = set()

    def add(values, positive):
        row = tuple(sorted(v if planted[v] == (v in positive) else -v for v in values))
        if row in clauses:
            return False
        clauses.add(row)
        return True

    # Six disjoint clauses favour the witness over the complementary decoy.
    for i in range(0, 18, 3):
        triple = variables[i:i + 3]
        add(triple, triple)

    # Weight-two clauses defend each decoy bit against any single flip.
    for index, v in enumerate(variables):
        block = blocks[index // 7]
        local = [i for i in block if i != v]
        remote = [i for i in variables if i not in block]
        for _ in range(2 if index < 18 else 1):
            while True:
                a, b = rng.choice(local), rng.choice(remote)
                if add([v, a, b], [a, b]):
                    break

    while len(clauses) < CLAUSES:
        u, v = rng.sample(rng.choice(blocks), 2)
        w = rng.choice([i for i in variables if i not in (u, v)])
        values = [u, v, w]
        add(values, rng.sample(values, rng.choice([1, 2])))

    def points(row):
        return sum(any(row[abs(k)] == int(k > 0) for k in clause) for clause in clauses)

    assert points(planted) == CLAUSES and points(decoy) == CLAUSES - 6
    for i in variables:
        assert points(decoy | {i: planted[i]}) < points(decoy)
    public = sorted(clauses)
    rng.shuffle(public)
    return {"clauses": public, "n": N, "full": CLAUSES}


def gate_catalogue():
    return [(target, controls)
            for target in range(4)
            for n in range(3)
            for controls in itertools.combinations([i for i in range(4) if i != target], n)]


def circuit(seed):
    rng = random.Random(seed)
    gates = gate_catalogue()
    support = [set((t, *cs)) for t, cs in gates]
    while True:
        ids = [rng.randrange(len(gates))]
        while len(ids) < MAX_GATES:
            prev = ids[-1]
            ids.append(rng.choice([j for j in range(len(gates))
                                   if j != prev and support[j] & support[prev]]))
        if set.union(*(support[i] for i in ids)) != set(range(4)):
            continue
        if {len(gates[i][1]) for i in ids} != {0, 1, 2}:
            continue
        table = list(range(16))
        for gate in ids:
            t, cs = gates[gate]
            flip = 1 << t
            mask = sum(1 << i for i in cs)
            table = [x ^ flip if (x & mask) == mask else x for x in table]
        if sum(i != value for i, value in enumerate(table)) >= 8:
            assert sorted(table) == list(range(16))
            return {"table": table, "cap": MAX_GATES, "full": 64}


def native_line(case):
    if case["task"] == "sat":
        data = [case["n"], len(case["clauses"]), *itertools.chain(*case["clauses"])]
    else:
        data = [case["cap"], *case["table"]]
    return " ".join(map(str, [case["id"], case["task"], case["search_seed"], *data]))


def main():
    if sys.argv[1:] == ["commit-seeds"]:
        used = set()

        def fresh():
            while (seed := secrets.randbits(64)) in used:
                pass
            used.add(seed)
            return seed

        plan = [{"id": f"{task}-{i:02}", "task": task, "generator_seed": fresh(),
                 "search_seed": fresh()} for task in ("sat", "circuit") for i in range(1, 11)]
        with open("seeds.json", "x") as output:
            json.dump(plan, output, indent=2)
            output.write("\n")
        return
    if sys.argv[1:] != ["fixtures"]:
        raise SystemExit("use commit-seeds or fixtures")
    plan = json.loads(Path("seeds.json").read_text())
    cases = []
    for row in plan:
        make = sat if row["task"] == "sat" else circuit
        public = {key: row[key] for key in ("id", "task", "search_seed")}
        cases.append(public | make(row["generator_seed"]))
    with open("fixtures.json", "x") as output:
        json.dump(cases, output, indent=2)
        output.write("\n")
    with open("native-fixtures.txt", "x") as output:
        for case in cases:
            print(native_line(case), file=output)


if __name__ == "__main__":
    main()
