#!/usr/bin/env python3
"""S9 algorithm-hinge — target generator (single source of truth).

P1: exact non-affine multi-output Boolean circuit synthesis: target = truth table
    (bitmask over the 2^n input rows, bit x = f(x)). A reference circuit is kept
    only (i) to certify that a solution with `ref_gates` gates exists and
    (ii) as the naive/human baseline for the "cycles saved" metric. Arms see the
    truth table only.
P2: sorting network instances: target = (N, C_budget); verification is the exact
    0-1 principle. The `shuffle` variant (for the G2 leak gate) is
    sigma o sort (a random wire permutation applied to the sorted output), which
    no genuine sorting network can satisfy except by accident.

Gate library (C2-native, 5 ops):
  0 XOR(a,b)  1 AND(a,b)  2 OR(a,b)  3 ANDN(a,b)=a&~b  4 NOT(a)
Wire space: 0..n-1 = inputs, n = CONST0, n+1 = CONST1, then gates append.
"""
import hashlib
import json
import os
import sys

OPS = ["XOR", "AND", "OR", "ANDN", "NOT"]
NOP = len(OPS)


def sub_seed(*parts):
    h = hashlib.blake2b(("|".join(str(p) for p in parts)).encode(), digest_size=8).digest()
    return int.from_bytes(h, "big")


class Rng:
    """splitmix64 — deliberately simple and identical in spirit to the C++ engine."""

    def __init__(self, seed):
        self.s = seed & 0xFFFFFFFFFFFFFFFF

    def next(self):
        self.s = (self.s + 0x9E3779B97F4A7C15) & 0xFFFFFFFFFFFFFFFF
        z = self.s
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & 0xFFFFFFFFFFFFFFFF
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & 0xFFFFFFFFFFFFFFFF
        return z ^ (z >> 31)

    def below(self, k):
        return self.next() % k

    def real(self):
        return (self.next() >> 11) / float(1 << 53)


def sim(n, gates, taps):
    """Reference simulator over explicit row lists (independent data path)."""
    nrows = 1 << n
    wires = []
    for i in range(n):
        wires.append([(x >> i) & 1 for x in range(nrows)])
    wires.append([0] * nrows)
    wires.append([1] * nrows)
    for (op, a, b) in gates:
        wa, wb = wires[a], wires[b]
        if op == 0:
            wires.append([wa[k] ^ wb[k] for k in range(nrows)])
        elif op == 1:
            wires.append([wa[k] & wb[k] for k in range(nrows)])
        elif op == 2:
            wires.append([wa[k] | wb[k] for k in range(nrows)])
        elif op == 3:
            wires.append([wa[k] & (1 - wb[k]) for k in range(nrows)])
        elif op == 4:
            wires.append([1 - wa[k] for k in range(nrows)])
        else:
            raise ValueError(op)
    return [wires[t] for t in taps]


def to_mask(bits):
    m = 0
    for x, v in enumerate(bits):
        if v:
            m |= 1 << x
    return m


def is_affine(mask, n):
    """f is affine over GF(2) iff f(x)^f(y)^f(0) == f(x^y) for all x,y."""
    f0 = (mask >> 0) & 1
    nrows = 1 << n
    for x in range(nrows):
        fx = (mask >> x) & 1
        for y in range(nrows):
            if (fx ^ ((mask >> y) & 1) ^ f0) != ((mask >> (x ^ y)) & 1):
                return False
    return True


def prune(n, gates, taps):
    """Drop dead gates (keep effective only); remap wires. Returns (gates, taps)."""
    nw = n + 2
    need = set()
    stack = list(taps)
    while stack:
        w = stack.pop()
        if w < nw:
            continue
        gi = w - nw
        if gi in need:
            continue
        need.add(gi)
        stack.append(gates[gi][1])
        stack.append(gates[gi][2])
    remap = {nw + i: nw + j for j, i in enumerate(sorted(need))}
    out = []
    for i in sorted(need):
        op, a, b = gates[i]
        out.append([op, remap.get(a, a), remap.get(b, b)])
    newtaps = [remap.get(t, t) for t in taps]
    return out, newtaps


def rand_circuit(rng, n, m, k):
    nw = n + 2
    gates = []

    def pick(i):
        avail = nw + i
        if i and rng.real() < 0.65:            # bias to recent wires -> effective circuits
            span = min(4, i)
            return nw + i - 1 - rng.below(span)
        return rng.below(avail)

    for i in range(k):
        op = rng.below(5)
        a = pick(i)
        b = pick(i)
        if op == 4:
            b = 0
        gates.append([op, a, b])
    taps = [nw + k - 1 - rng.below(min(3, k)) for _ in range(m)]
    return gates, taps


def fast_eval_masks(n, gates, taps):
    """Bitmask simulator (fast, used only for target-difficulty filtering)."""
    wires = [0] * (n + 2 + len(gates))
    for i in range(n):
        mm = 0
        for x in range(1 << n):
            if (x >> i) & 1:
                mm |= 1 << x
        wires[i] = mm
    wires[n] = 0
    wires[n + 1] = (1 << (1 << n)) - 1
    for k, (op, a, b) in enumerate(gates):
        A, B = wires[a], wires[b]
        wires[n + 2 + k] = (A ^ B) if op == 0 else (A & B) if op == 1 else (A | B) if op == 2 \
            else (A & ~B) if op == 3 else (~A & wires[n + 1])
    return [wires[t] for t in taps]


def degree(mask, n):
    """Algebraic degree of a Boolean function via Moebius transform."""
    f = [(mask >> x) & 1 for x in range(1 << n)]
    deg = 0
    for i in range(n):
        bit = 1 << i
        for x in range(1 << n):
            if x & bit:
                f[x] ^= f[x ^ bit]
    for x in range(1, 1 << n):
        if f[x]:
            deg = max(deg, bin(x).count("1"))
    return deg


def depends_on_all(mask, n):
    """Every input variable must matter for this output (no free wires)."""
    for i in range(n):
        bit = 1 << i
        hit = False
        for x in range(1 << n):
            if not (x & bit) and ((mask >> x) & 1) != ((mask >> (x | bit)) & 1):
                hit = True
                break
        if not hit:
            return False
    return True


def n_dep(mask, n):
    c = 0
    for i in range(n):
        bit = 1 << i
        for x in range(1 << n):
            if not (x & bit) and ((mask >> x) & 1) != ((mask >> (x | bit)) & 1):
                c += 1
                break
    return c


def too_easy(n, m, masks, rng, tries=30000, maxg=5):
    """True if some random circuit with <= maxg gates reproduces the truth table."""
    want = tuple(masks)
    for _ in range(tries):
        k = 1 + rng.below(maxg)
        gates, taps = rand_circuit(rng, n, m, k)
        got = fast_eval_masks(n, gates, taps)
        if tuple(got) == want:
            return True
    return False


def make_construct(rng, n, m, kmin, kmax, maxg_filter=5, min_dep=None):
    """Random non-affine target with a certified solution (ref_gates) and a verified
    floor of difficulty: no random circuit with <= maxg_filter gates reproduces it."""
    if min_dep is None:
        min_dep = n - 1
    for _ in range(400000):
        k = kmin + rng.below(kmax - kmin + 1)
        gates, taps = rand_circuit(rng, n, m, k)
        gates, taps = prune(n, gates, taps)
        if not (kmin <= len(gates) <= kmax):
            continue
        masks = fast_eval_masks(n, gates, taps)
        if any(is_affine(mm, n) for mm in masks):
            continue
        if any(degree(mm, n) < 2 for mm in masks):
            continue
        nrows = 1 << n
        lo, hi = int(0.25 * nrows), int(0.75 * nrows)
        if any(not (lo <= bin(mm).count("1") <= hi) for mm in masks):   # balanced outputs
            continue
        if max(n_dep(mm, n) for mm in masks) < n:      # every input matters to some output
            continue
        if min(n_dep(mm, n) for mm in masks) < min_dep:
            continue
        if len(set(masks)) < m:
            continue
        if too_easy(n, m, masks, rng, tries=1500, maxg=maxg_filter):
            continue
        if too_easy(n, m, masks, rng, tries=25000, maxg=maxg_filter):
            continue
        return gates, taps, masks
    raise RuntimeError("target generation failed (n=%d)" % n)


# ---- canonical human constructions -------------------------------------------
def canon_full_adder(n):
    # inputs x0=a, x1=b, x2=cin. wires: 0,1,2 inputs; 3=0; 4=1
    # wires: 0=a 1=b 2=cin 3=x3 4=CONST0 5=CONST1 ; gate k -> wire 6+k
    g = [
        [0, 0, 1],   # w6  a^b
        [0, 6, 2],   # w7  sum = a^b^cin
        [1, 0, 1],   # w8  a&b
        [1, 6, 2],   # w9  (a^b)&cin
        [2, 8, 9],   # w10 carry = ab | (a^b)cin
    ]
    return g, [7, 10]


def canon_threshold2(n):
    # n=4: inputs 0..3, CONST0=4, CONST1=5 ; gate k -> wire 6+k
    # out0 = (popcount(x) >= 2)   (non-affine, 11 gates)
    # out1 = x0x1 | x2x3          (non-affine, shares the pair-ANDs)
    g = [
        [1, 0, 1],  # 6  a&b
        [1, 2, 3],  # 7  c&d
        [1, 0, 2],  # 8  a&c
        [1, 0, 3],  # 9  a&d
        [1, 1, 2],  # 10 b&c
        [1, 1, 3],  # 11 b&d
        [2, 6, 7],  # 12 ab + cd
        [2, 8, 9],  # 13 ac + ad
        [2, 10, 11],  # 14 bc + bd
        [2, 12, 13],  # 15 ab+cd+ac+ad
        [2, 15, 14],  # 16 thr(>=2)
    ]
    return g, [16, 12]


def build_p1(seed_word, tag):
    rng = Rng(sub_seed("s9-p1", seed_word, tag))
    inst = []
    # TRAIN: 4 construct (n=4) + 2 canon
    for j in range(4):
        gates, taps, masks = make_construct(rng, 4, 2, 4, 6, maxg_filter=3)
        inst.append(dict(id="P1-%s-TR-%d" % (tag, j + 1), kind="construct", n=4, m=2,
                         gates=gates, taps=taps, masks=masks, ref_gates=len(gates)))
    for j, (name, fn) in enumerate([("full_adder", canon_full_adder), ("thr2_pairs", canon_threshold2)]):
        gates, taps = fn(4)
        gates, taps = prune(4, gates, taps)
        masks = [to_mask(o) for o in sim(4, gates, taps)]
        # independent brute-force check of the canonical spec
        if name == "full_adder":
            exp = [((x & 1) ^ ((x >> 1) & 1) ^ ((x >> 2) & 1)) for x in range(16)]
            exp2 = [(((x & 1) + ((x >> 1) & 1) + ((x >> 2) & 1)) >= 2) * 1 for x in range(16)]
        else:
            exp = [1 if bin(x & 15).count("1") >= 2 else 0 for x in range(16)]
            exp2 = [1 if (((x & 1) and ((x >> 1) & 1)) or (((x >> 2) & 1) and ((x >> 3) & 1))) else 0
                    for x in range(16)]
        assert masks[0] == to_mask(exp), (name, "out0 mismatch", "%08x" % masks[0], "%08x" % to_mask(exp))
        assert masks[1] == to_mask(exp2), (name, "out1 mismatch", "%08x" % masks[1], "%08x" % to_mask(exp2))
        inst.append(dict(id="P1-%s-TR-%s" % (tag, name), kind="canon_" + name, n=4, m=2,
                         gates=gates, taps=taps, masks=masks, ref_gates=len(gates)))
    # HELD-OUT: 2 construct n=4, 2 construct n=5 (larger input count, never trained)
    for j in range(2):
        gates, taps, masks = make_construct(rng, 4, 2, 4, 6, maxg_filter=3)
        inst.append(dict(id="P1-%s-HO-%d" % (tag, j + 1), kind="construct_n4", n=4, m=2,
                         gates=gates, taps=taps, masks=masks, ref_gates=len(gates)))
    for j in range(2):
        gates, taps, masks = make_construct(rng, 5, 2, 5, 7, maxg_filter=4)
        inst.append(dict(id="P1-%s-HO-%d" % (tag, 3 + j), kind="construct_n5", n=5, m=2,
                         gates=gates, taps=taps, masks=masks, ref_gates=len(gates)))
    return inst


def build_p2(seed_word, tag):
    out = []
    for (N, budget, hid) in [(8, 21, "TR-1"), (9, 26, "HO-1"), (10, 30, "HO-2")]:
        out.append(dict(id="P2-%s-%s" % (tag, hid), N=N, C_budget=budget, kind="sort%d" % N))
    return out


def write_tgt(path, p1, p2):
    with open(path, "w") as f:
        for it in p1:
            gb = it["ref_gates"] + 2 if it["kind"].startswith("construct") else (12 if it["n"] == 4 else 15)
            f.write("P1 %s %d %d %d %d %08x %08x %s\n" % (
                it["id"], it["n"], it["m"], gb,
                it["ref_gates"], it["masks"][0], it["masks"][1], it["kind"]))
        for it in p2:
            f.write("P2 %s %d %d\n" % (it["id"], it["N"], it["C_budget"]))


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else "targets"
    os.makedirs(outdir, exist_ok=True)
    seeds = {"S1": 1, "S2": 2, "S3": 3, "S4": 4, "S5": 5, "CAL1": 22801, "CAL2": 22802}
    manifest = {}
    for tag, sw in seeds.items():
        p1 = build_p1(sw, tag)
        p2 = build_p2(sw, tag)
        write_tgt(os.path.join(outdir, "targets_%s.tgt" % tag), p1, p2)
        with open(os.path.join(outdir, "targets_%s.json" % tag), "w") as f:
            json.dump({"seed_word": sw, "P1": p1, "P2": p2}, f, indent=1)
        manifest[tag] = dict(seed_word=sw,
                             p1=[dict(id=i["id"], n=i["n"], ref_gates=i["ref_gates"],
                                      gbudget=((i["ref_gates"] + 2) if i["kind"].startswith("construct") else (12 if i["n"] == 4 else 15)),
                                      masks=["%08x" % mm for mm in i["masks"]], kind=i["kind"]) for i in p1],
                             p2=p2)
    with open(os.path.join(outdir, "manifest.json"), "w") as f:
        json.dump(manifest, f, indent=1)
    # publish hashes
    with open(os.path.join(outdir, "SHA256SUMS"), "w") as f:
        for fn in sorted(os.listdir(outdir)):
            if fn == "SHA256SUMS":
                continue
            h = hashlib.sha256(open(os.path.join(outdir, fn), "rb").read()).hexdigest()
            f.write("%s  %s\n" % (h, fn))
    print("wrote targets to", outdir)


if __name__ == "__main__":
    main()
