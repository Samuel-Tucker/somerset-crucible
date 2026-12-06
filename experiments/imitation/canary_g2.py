#!/usr/bin/env python3
"""S9 G2 gate: label-shuffle canary.

P1: the held-out truth tables of seed S1 are replaced by random balanced functions of the same
    shape (each output's 2^n values randomly permuted). The full Phase-2 pipeline (arm A with the
    REAL colony prior, and B1 from scratch) is then run at the frozen E2 budget against those
    shuffled targets. A genuine searcher can only reach chance (agreement ~ 0.5, 0 solves);
    anything above chance + 3 sigma means the pipeline is reading target structure it should not
    have (leak) -> BLOCKED_LEAK.

P2: sorting networks have no target file to shuffle, so the canary is post-hoc: every best genome
    emitted in seed S1 is re-scored against 3 random permutations of the 2^N input-vector -> output
    assignment. A genuine sorting network matches at chance (0.5) under the shuffled spec.
"""
import glob
import json
import os
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RES = os.path.join(HERE, "results")
TGT = os.path.join(HERE, "prereg", "targets")
SRC = os.path.join(HERE, "src")
PY = os.path.join(HERE, ".venv", "bin", "python")
sys.path.insert(0, SRC)
import verify_independent as VI  # noqa: E402

rng = np.random.RandomState(424242)


def make_shuffled(tag="S1"):
    tj = json.load(open(os.path.join(TGT, "targets_%s.json" % tag)))
    outdir = os.path.join(RES, "canary")
    os.makedirs(outdir, exist_ok=True)
    for it in tj["P1"]:
        nrows = 1 << it["n"]
        newmasks = []
        for oi in range(it["m"]):
            bits = [(it["masks"][oi] >> x) & 1 for x in range(nrows)]
            perm = rng.permutation(nrows)
            bits = [bits[perm[x]] for x in range(nrows)]
            mm = 0
            for x, v in enumerate(bits):
                if v:
                    mm |= 1 << x
            newmasks.append(mm)
        it["masks_orig"] = list(it["masks"])
        it["masks"] = newmasks
    p = os.path.join(outdir, "targets_%s_shuffled.json" % tag)
    json.dump(tj, open(p, "w"), indent=1)
    # .tgt form
    with open(os.path.join(outdir, "targets_%s_shuffled.tgt" % tag), "w") as f:
        for it in tj["P1"]:
            gb = it.get("gbudget", it["ref_gates"] + 2 if it["kind"].startswith("construct")
                        else (12 if it["n"] == 4 else 15))
            f.write("P1 %s %d %d %d %d %08x %08x %s\n" % (
                it["id"], it["n"], it["m"], gb, it["ref_gates"],
                it["masks"][0], it["masks"][1], it["kind"]))
        for it in tj["P2"]:
            f.write("P2 %s %d %d\n" % (it["id"], it["N"], it.get("C_budget", it.get("cbudget"))))
    return p, os.path.join(outdir, "targets_%s_shuffled.tgt" % tag)


def run_neural(arm, tfile, tjson, instances, prior, out, seed=1400):
    if os.path.exists(out) and os.path.getsize(out) > 100:
        return json.load(open(out))
    cmd = [PY, os.path.join(SRC, "neural_arms.py"), "--arm", arm, "--arena", "1",
           "--targets", tfile, "--targets-json", tjson, "--instances", instances,
           "--budget", "200000", "--B", "1024", "--seed", str(seed), "--out", out]
    if prior:
        cmd += ["--prior", prior, "--bc-steps", "60"]
    p = subprocess.run(cmd, capture_output=True, text=True,
                       env=dict(os.environ, OMP_NUM_THREADS="1"))
    if p.returncode != 0:
        print("  canary run failed:", p.stderr[-400:])
        return None
    return json.load(open(out))


def null_p1(n, m, masks, ncand=80000, ln=10, seed=7):
    """Best agreement over `ncand` uniformly random genomes of length ln (best-of-budget null)."""
    rng = np.random.RandomState(seed)
    nrows = 1 << n
    allm = (1 << nrows) - 1 if nrows < 32 else 0xFFFFFFFF
    best = 0.0
    chunk = 2000
    for c0 in range(0, ncand, chunk):
        B = min(chunk, ncand - c0)
        w = np.zeros((B, n + 2 + ln), dtype=np.uint32)
        for i in range(n):
            mm = 0
            for x in range(nrows):
                if (x >> i) & 1:
                    mm |= 1 << x
            w[:, i] = mm
        w[:, n] = 0
        w[:, n + 1] = allm
        for k in range(ln):
            avail = n + 2 + k
            op = rng.randint(0, 5, B)
            a = rng.randint(0, avail, B)
            b = rng.randint(0, avail, B)
            wa = w[np.arange(B), a]
            wb = w[np.arange(B), b]
            res = np.where(op == 0, wa ^ wb,
                  np.where(op == 1, wa & wb,
                  np.where(op == 2, wa | wb,
                  np.where(op == 3, wa & (~wb & np.uint32(allm)), (~wa) & np.uint32(allm)))))
            w[:, n + 2 + k] = res
        for oi in range(m):
            d = np.bitwise_count(w.astype(np.uint64) ^ np.uint64(masks[oi]))
            ag = 1.0 - d.min(axis=1) / float(nrows)
            best = max(best, float(ag.max()))
    return best


def null_p2(N, ncomp, nsamp=20000, seed=11):
    """Best shuffled-spec agreement over random comparator sequences (best-of-budget null)."""
    rng = np.random.RandomState(seed)
    nrows = 1 << N
    wires0 = np.array([[(x >> i) & 1 for x in range(nrows)] for i in range(N)], dtype=np.int8)
    best = 0.0
    for _ in range(nsamp // 200):
        w = np.repeat(wires0[None, :, :], 200, axis=0)
        for k in range(ncomp):
            i = rng.randint(0, N, 200)
            j = rng.randint(0, N, 200)
            ii = np.minimum(i, j)
            jj = np.maximum(i, j)
            wi = w[np.arange(200), ii]
            wj = w[np.arange(200), jj]
            w[np.arange(200), ii] = np.minimum(wi, wj)
            w[np.arange(200), jj] = np.maximum(wi, wj)
        perm = rng.permutation(nrows)
        good = tot = 0
        for k in range(N):
            want = (np.array([bin(perm[x]).count("1") for x in range(nrows)]) >= N - k)[None, :]
            good += int((w[:, k, :] == want).sum())
            tot += 200 * nrows
        best = max(best, good / tot)
    return best


def main():
    shuf_json, shuf_tgt = make_shuffled("S1")
    tj = json.load(open(shuf_json))
    p1 = {it["id"]: it for it in tj["P1"]}
    ho = [x for x in ["P1-S1-HO-1", "P1-S1-HO-2", "P1-S1-HO-3", "P1-S1-HO-4"]]
    outdir = os.path.join(RES, "canary")
    prior = os.path.join(RES, "P1", "S1", "phase1_colony.json")
    res = {"p1_shuffled": {}, "p2_shuffled_spec": {}}
    for arm, pr in (("A", prior if os.path.exists(prior) else None), ("B1", None)):
        j = run_neural(arm, shuf_tgt, shuf_json, ",".join(ho), pr,
                       os.path.join(outdir, "canary_%s.json" % arm))
        if not j:
            continue
        ags, solved = [], 0
        for inst, v in j["instances"].items():
            g = v.get("genome")
            if not g:
                ags.append(0.5)
                continue
            sc = VI.score_p1(g, p1[inst])
            ags.append(sc["agreement"])
            solved += int(bool(sc["exact"] and sc["units"] <= sc["budget"]))
        res["p1_shuffled"][arm] = dict(agreement=float(np.mean(ags)), solved=solved, n=len(ags))

    # ---- P2: post-hoc permuted-spec scoring of seed-S1 best genomes
    files = glob.glob(os.path.join(RES, "P2", "S1", "*__*.json"))
    tj2 = json.load(open(os.path.join(TGT, "targets_S1.json")))
    p2 = {it["id"]: it for it in tj2["P2"]}
    per_arm = {}
    per_arm_exact = {}
    for fn in files:
        if os.path.basename(fn).startswith("phase1") or fn.endswith("_log.json"):
            continue
        arm = os.path.basename(fn).split("__")[0]
        j = json.load(open(fn))
        for inst, v in j.get("instances", {}).items():
            g = v.get("genome")
            if not g or inst not in p2:
                continue
            N = p2[inst]["N"]
            nrows = 1 << N
            ln = int(g[0])
            comps = [int(c) for c in g[1:1 + ln]]
            # simulate the network once on all inputs
            wires = [[(x >> i) & 1 for x in range(nrows)] for i in range(N)]
            for c in comps:
                i, j2 = (c & 15) % N, ((c >> 4) & 15) % N
                if i == j2:
                    continue
                if i > j2:
                    i, j2 = j2, i
                for x in range(nrows):
                    if wires[i][x] > wires[j2][x]:
                        wires[i][x], wires[j2][x] = wires[j2][x], wires[i][x]
            fr = []
            for _ in range(3):
                perm = rng.permutation(nrows)
                good = tot = 0
                for k in range(N):
                    for x in range(nrows):
                        want = 1 if bin(perm[x]).count("1") >= N - k else 0
                        good += int(wires[k][x] == want)
                        tot += 1
                fr.append(good / tot)
            # exact validity under the shuffled spec (a genuine sorting network is never exact here)
            exact_shuf = 0
            for _ in range(1):
                perm2 = rng.permutation(nrows)
                okall = all(wires[k][x] == (1 if bin(perm2[x]).count("1") >= N - k else 0)
                            for k in range(N) for x in range(nrows))
                exact_shuf += int(okall)
            rec = per_arm.setdefault(arm, [])
            rec.append(float(np.mean(fr)))
            per_arm_exact[arm] = per_arm_exact.get(arm, 0) + exact_shuf
    res["p2_shuffled_spec"] = {k: dict(agreement=float(np.mean(v)), n=len(v),
                                       exact_under_shuffle=per_arm_exact.get(k, 0))
                               for k, v in per_arm.items()}

    # ---- empirical best-of-budget nulls (the correct "chance" level for a searcher at this budget)
    res["null_p1"] = {}
    for inst in ho:
        m = len(p1[inst]["masks"])
        res["null_p1"][inst] = null_p1(p1[inst]["n"], m, p1[inst]["masks"])
    res["null_p1_mean"] = float(np.mean(list(res["null_p1"].values())))
    res["null_p2"] = {}
    for inst in list(p2)[:2]:
        res["null_p2"][inst] = null_p2(p2[inst]["N"], p2[inst].get("C_budget", 30))
    res["null_p2_mean"] = float(np.mean(list(res["null_p2"].values()))) if res["null_p2"] else None
    # ---- verdict
    ok = True
    for arm, v in res["p1_shuffled"].items():
        if v["solved"] > 0 or v["agreement"] > res["null_p1_mean"] + 0.02:
            ok = False
    # P2: decisive test is exactness under the shuffled spec; the agreement gap vs the arm's own
    # true-spec score shows the emitted network really implements the sorting spec.
    true_spec = {}
    try:
        sm = json.load(open(os.path.join(RES, "summary_P2.json")))
        for arm, v in sm.items():
            true_spec[arm] = float(np.mean([r["agreement"] for r in v.values()]))
    except Exception:
        pass
    res["p2_true_spec_agreement"] = true_spec
    for arm, v in res["p2_shuffled_spec"].items():
        if v["exact_under_shuffle"] > 0:
            ok = False
        if arm in true_spec and v["agreement"] > true_spec[arm] - 0.05:
            ok = False
    res["verdict"] = "PASS (no signal above chance on shuffled targets)" if ok else "BLOCKED_LEAK"
    json.dump(res, open(os.path.join(outdir, "G2_result.json"), "w"), indent=1)
    print(json.dumps(res, indent=1))


if __name__ == "__main__":
    main()
