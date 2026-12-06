#!/usr/bin/env python3
"""S9 verification module + G1 gate.

Independent data path from both the C++ engine and the target generator: per-row Python lists,
explicit wire bookkeeping, gate semantics re-derived from the pre-registered library. Also
recomputes every target truth table from its reference circuit (spec cross-check).

CLI:
  verify_independent.py --targets targets_S1.json --claims claims.json   # G1 gate, exit 3 on failure
Module: score_p1(genome, target), score_p2(genome, target)
"""
import argparse
import json


def run_circuit(n, gates, taps):
    nrows = 1 << n
    w = [[(x >> i) & 1 for x in range(nrows)] for i in range(n)]
    w.append([0] * nrows)
    w.append([1] * nrows)
    for (op, a, b) in gates:
        A, B = w[a], w[b]
        if op == 0:
            w.append([1 if A[k] != B[k] else 0 for k in range(nrows)])
        elif op == 1:
            w.append([1 if (A[k] and B[k]) else 0 for k in range(nrows)])
        elif op == 2:
            w.append([1 if (A[k] or B[k]) else 0 for k in range(nrows)])
        elif op == 3:
            w.append([1 if (A[k] and not B[k]) else 0 for k in range(nrows)])
        elif op == 4:
            w.append([1 if not A[k] else 0 for k in range(nrows)])
        else:
            raise ValueError("bad op %d" % op)
    return [w[t] for t in taps]


def decode_p1(genome, n):
    ln, t0, t1 = int(genome[0]), int(genome[1]), int(genome[2])
    cods = [int(c) for c in genome[3:3 + ln]]
    gates = []
    for k, c in enumerate(cods):
        avail = n + 2 + k
        op = c & 7
        if op > 4:
            op -= 5
        gates.append((op, ((c >> 3) & 31) % avail, ((c >> 8) & 31) % avail))
    total = n + 2 + ln
    taps = [t0 % total, t1 % total]
    return gates, taps


def score_p1(genome, target):
    n, m = target["n"], target["m"]
    gates, taps = decode_p1(genome, n)
    nrows = 1 << n
    outs = run_circuit(n, gates, taps)
    correct_bits = 0
    exact = True
    for o in range(m):
        tm = target["masks"][o]
        for x in range(nrows):
            want = (tm >> x) & 1
            if outs[o][x] == want:
                correct_bits += 1
            else:
                exact = False
    need = set()
    stack = list(taps)
    while stack:
        wv = stack.pop()
        if wv < n + 2:
            continue
        gi = wv - (n + 2)
        if gi in need or gi >= len(gates):
            continue
        need.add(gi)
        stack.append(gates[gi][1])
        stack.append(gates[gi][2])
    dep = [0] * (n + 2 + len(gates))
    for k, (op, a, b) in enumerate(gates):
        dep[n + 2 + k] = max(dep[a], dep[b]) + 1
    depth = max([dep[n + 2 + k] for k in need], default=0)
    return dict(agreement=correct_bits / float(nrows * m), exact=bool(exact), units=len(need),
                depth=depth, cost=len(need) + depth, budget=target.get("gbudget"))


def score_p2(genome, target):
    N = target["N"]
    ln = int(genome[0])
    comps = [int(c) for c in genome[1:1 + ln]]
    nrows = 1 << N
    wires = [[(x >> i) & 1 for x in range(nrows)] for i in range(N)]
    dep = [0] * N
    for c in comps:
        i, j = (c & 15) % N, ((c >> 4) & 15) % N
        if i == j:
            continue
        if i > j:
            i, j = j, i
        for x in range(nrows):
            if wires[i][x] > wires[j][x]:
                wires[i][x], wires[j][x] = wires[j][x], wires[i][x]
        d = max(dep[i], dep[j]) + 1
        dep[i] = d
        dep[j] = d
    bad = 0
    for x in range(nrows):
        pc = bin(x).count("1")
        for k in range(N):
            if wires[k][x] != (1 if pc >= N - k else 0):
                bad += 1
    return dict(agreement=1.0 - bad / float(nrows * N), exact=(bad == 0), units=len(comps),
                depth=max(dep), cost=len(comps) + max(dep), budget=target.get("cbudget"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--targets", required=True)
    ap.add_argument("--claims", required=True)
    args = ap.parse_args()
    tj = json.load(open(args.targets))
    claims = json.load(open(args.claims))
    p1 = {it["id"]: it for it in tj["P1"]}
    p2 = {it["id"]: it for it in tj["P2"]}
    bad, nchecked = 0, 0
    print("== G1 independent verification ==")
    # 1. recompute every target spec from its reference circuit
    for tid, it in p1.items():
        outs = run_circuit(it["n"], [tuple(g) for g in it["gates"]], it["taps"])
        for oi in range(it["m"]):
            mask = 0
            for x, v in enumerate(outs[oi]):
                if v:
                    mask |= 1 << x
            if mask != it["masks"][oi]:
                print("  SPEC MISMATCH", tid, oi, hex(mask), hex(it["masks"][oi]))
                bad += 1
    print("  P1 target specs recomputed: %d (mismatches %d)" % (len(p1), bad))
    # 2. claims
    for c in claims.get("P1", []):
        s = score_p1(c["genome"], p1[c["id"]])
        nchecked += 1
        ok = s["exact"] and s["units"] <= s["budget"]
        print("  P1 %-30s exact=%-5s units=%-3d budget=%-3d ok=%s" %
              (c["id"], s["exact"], s["units"], s["budget"], ok))
        if not ok:
            bad += 1
    for c in claims.get("P2", []):
        s = score_p2(c["genome"], p2[c["id"]])
        nchecked += 1
        ok = s["exact"] and s["units"] <= s["budget"]
        print("  P2 %-30s sorts=%-5s comps=%-3d budget=%-3d ok=%s" %
              (c["id"], s["exact"], s["units"], s["budget"], ok))
        if not ok:
            bad += 1
    print("== claims checked %d, failures %d ==" % (nchecked, bad))
    return 0 if bad == 0 else 3


if __name__ == "__main__":
    raise SystemExit(main())
