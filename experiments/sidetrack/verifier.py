"""Independent scoring by literal truth and explicit four-wire gate simulation."""
import itertools
import sys


def score(case, candidate):
    if case["task"] == "sat":
        if not isinstance(candidate, str) or len(candidate) != case["n"] or set(candidate) - {"0", "1"}:
            raise ValueError("expected an assignment bit string")
        return sum(
            any((candidate[abs(term) - 1] == "1") == (term > 0) for term in clause)
            for clause in case["clauses"]
        )
    if not isinstance(candidate, list) or len(candidate) > case["cap"]:
        raise ValueError("expected a list of gate IDs up to the given cap")
    if any(type(gate) is not int or not 0 <= gate < 28 for gate in candidate):
        raise ValueError("gate ID outside 0–27")
    catalogue = [(target, choice)
                 for target in range(4)
                 for count in range(3)
                 for choice in itertools.combinations([wire for wire in range(4) if wire != target], count)]
    matches = 0
    for value, expected in enumerate(case["table"]):
        wires = [int(bit) for bit in reversed(f"{value:04b}")]
        for gate in candidate:
            target, controls = catalogue[gate]
            if all(wires[wire] == 1 for wire in controls):
                wires[target] = 1 - wires[target]
        matches += sum(wires[wire] == ((expected >> wire) & 1) for wire in range(4))
    return matches


def selftest():
    sat = {"task": "sat", "n": 3, "clauses": [[1, -2, 3], [-1, 2, -3]]}
    assert score(sat, "000") == 2 and score(sat, "010") == 1
    circuit = {"task": "circuit", "cap": 9, "table": list(range(16))}
    assert score(circuit, []) == 64 and score(circuit, [0]) == 48
    assert score(circuit, [6, 6]) == 64 and score(circuit, [6]) == 60
    for invalid in ([True], [-1], [28], [0] * 10):
        try:
            score(circuit, invalid)
        except ValueError:
            continue
        raise AssertionError(f"Accepted {invalid}")
    print("Independent verifier self-test passed")


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit("use selftest")
    selftest()
