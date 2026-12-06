#!/usr/bin/env python3
"""S9 neural arms (B1 / B3 / C and Arm A's Phase-2 motif-conditioned searcher).

Numeric core: numpy (exact bitmask circuit simulation).  Learner: PyTorch CPU.
Identical architecture / optimiser / budget accounting for A / B3 / C; only the PRIOR DATA
differs:
  A   colony museum + distilled Meme64 motif bank (C++ Phase-1 output)
  B3  expert bank = TRAIN reference circuits (construction/human solutions)
  C   random archive (same volume / same BC steps as A)
  B1  no prior at all (no behaviour cloning) -- policy-gradient from scratch

Budget unit = one candidate circuit evaluated (one episode = B evaluations).
Policy reward: r = exact_new_wire_agreement - 0.02 * gates  (engine fitness without the depth
term; all CLAIMED solutions are re-scored exactly by replay_metrics() and then re-verified by
the independent verifier -- see ../verify_independent.py).
"""
import argparse
import copy
import json
import os
import sys
import time

import numpy as np
import torch
import torch.nn as nn

torch.set_num_threads(1)
OPS = 5


def load_targets(path):
    t1, t2 = [], []
    for line in open(path):
        f = line.split()
        if not f:
            continue
        if f[0] == "P1":
            t1.append(dict(id=f[1], n=int(f[2]), m=int(f[3]), gbudget=int(f[4]),
                           refgates=int(f[5]), masks=[int(f[6], 16), int(f[7], 16)], kind=f[8]))
        elif f[0] == "P2":
            t2.append(dict(id=f[1], N=int(f[2]), cbudget=int(f[3]), kind="sort"))
    return t1, t2


def bcount(x):
    """Population count of an unsigned int array -> float counts."""
    return np.bitwise_count(np.ascontiguousarray(x).astype(np.uint64))


# ------------------------------------------------------------------ P1 numpy env
class P1Env:
    def __init__(self, n, m, masks, maxlen=12, motifs=()):
        self.n, self.m, self.maxlen = n, m, maxlen
        self.nrows = 1 << n
        self.all = (1 << self.nrows) - 1 if self.nrows < 32 else 0xFFFFFFFF
        self.tt = np.array(masks[:m], dtype=np.uint32)
        self.W = n + 2 + maxlen
        inits = []
        for i in range(n):
            mm = 0
            for x in range(self.nrows):
                if (x >> i) & 1:
                    mm |= 1 << x
            inits.append(mm)
        inits += [0, self.all]
        inits += [0] * (self.W - len(inits))
        self.init_w = np.array(inits, dtype=np.uint32)
        self.motifs = [list(x) for x in motifs]
        self.K = max(1, len(self.motifs))

    def reset(self, B):
        self.B = B
        self.w = np.repeat(self.init_w[None, :], B, axis=0).copy()
        self.len = np.zeros(B, dtype=np.int64)
        self.best = np.full((B, self.m), float(self.nrows), dtype=np.float32)
        self.last = np.full((B, self.m), float(self.nrows), dtype=np.float32)
        self.bestfit = np.zeros(B, dtype=np.float32)

    @property
    def feat_dim(self):
        return 3 + 2 * self.m + 8 * self.m

    def features(self):
        B = self.B
        tf = []
        for o in range(self.m):
            mm = int(self.tt[o])
            tf += [(mm >> (8 * k)) & 0xFF for k in range(8)]
        f = np.concatenate([
            np.full((B, 1), self.n / 5.0, dtype=np.float32),
            (self.len / self.maxlen).astype(np.float32)[:, None],
            self.best / self.nrows,
            self.last / self.nrows,
            np.full((B, 1), self.K / 32.0, dtype=np.float32),
            np.repeat(np.array(tf, dtype=np.float32)[None, :] / 255.0, B, axis=0),
        ], axis=1)
        return torch.from_numpy(f)

    def apply(self, idx, op, a, b):
        n, W = self.n, self.W
        avail = np.minimum(n + 2 + self.len[idx], W)
        a = np.mod(a, avail)
        b = np.mod(b, avail)
        wa = self.w[idx, a]
        wb = self.w[idx, b]
        res = np.zeros_like(wa)
        for o in range(5):
            m = (op == o)
            if not m.any():
                continue
            if o == 0:
                v = wa ^ wb
            elif o == 1:
                v = wa & wb
            elif o == 2:
                v = wa | wb
            elif o == 3:
                v = wa & (~wb & np.uint32(self.all))
            else:
                v = (~wa) & np.uint32(self.all)
            res = np.where(m, v, res)
        pos = np.minimum(n + 2 + self.len[idx], W - 1)
        self.w[idx, pos] = res
        self.len[idx] += 1
        d = bcount(res[:, None] ^ self.tt[None, :]).astype(np.float32)
        self.last[idx] = d
        self.best[idx] = np.minimum(self.best[idx], d)
        return a, b

    def act_motif(self, idx, mot):
        out = []
        for c in range(4):
            mc = np.array([int(self.motifs[int(q)][c]) for q in mot], dtype=np.int64)
            op = mc & 7
            op = np.where(op > 4, op - 5, op)
            a, b = self.apply(idx, op, (mc >> 3) & 31, (mc >> 8) & 31)
            out.append((op, a, b))
        return out

    def exact_and_taps(self):
        taps = []
        ok = np.ones(self.B, dtype=bool)
        for o in range(self.m):
            d = bcount(self.w ^ self.tt[o])
            t = d.argmin(axis=1)
            taps.append(t)
            ok &= (self.w[np.arange(self.B), t] == self.tt[o])
        return ok, taps


# ------------------------------------------------------------------ P2 numpy env
class P2Env:
    def __init__(self, N, maxcomp=32, motifs=()):
        self.N, self.maxcomp = N, maxcomp
        self.nrows = 1 << N
        self.nw = (self.nrows + 63) // 64
        inits = np.zeros((N, self.nw), dtype=np.uint64)
        for i in range(N):
            for x in range(self.nrows):
                if (x >> i) & 1:
                    inits[i, x >> 6] |= np.uint64(1) << np.uint64(x & 63)
        self.init_w = inits
        self.motifs = [list(x) for x in motifs]
        self.K = max(1, len(self.motifs))

    def reset(self, B):
        self.B = B
        self.w = np.repeat(self.init_w[None, :, :], B, axis=0).copy()
        self.len = np.zeros(B, dtype=np.int64)
        self.frac = np.zeros(B, dtype=np.float32)
        self.bestfrac = np.zeros(B, dtype=np.float32)

    @property
    def feat_dim(self):
        return 4

    def features(self):
        B = self.B
        f = np.concatenate([
            np.full((B, 1), self.N / 10.0, dtype=np.float32),
            (self.len / self.maxcomp).astype(np.float32)[:, None],
            self.frac[:, None],
            np.full((B, 1), self.K / 32.0, dtype=np.float32),
        ], axis=1)
        return torch.from_numpy(f)

    def _frac(self, w):
        viol = np.zeros((w.shape[0], self.nw), dtype=np.uint64)
        for k in range(self.N - 1):
            viol |= (w[:, k, :] & ~w[:, k + 1, :])
        return 1.0 - bcount(viol).sum(axis=1) / float(self.nrows)

    def apply(self, idx, i, j):
        N = self.N
        i = np.mod(i, N)
        j = np.mod(j, N)
        i2 = np.minimum(i, j)
        j2 = np.maximum(i, j)
        w = self.w[idx]
        wi = w[np.arange(w.shape[0]), i2]
        wj = w[np.arange(w.shape[0]), j2]
        lo, hi = wi & wj, wi | wj
        w[np.arange(w.shape[0]), i2] = lo
        w[np.arange(w.shape[0]), j2] = hi
        self.w[idx] = w
        self.len[idx] += 1
        fr = self._frac(w)
        self.frac[idx] = fr
        self.bestfrac[idx] = np.maximum(self.bestfrac[idx], fr)
        return i2, j2

    def act_motif(self, idx, mot):
        out = []
        for c in range(4):
            mc = np.array([int(self.motifs[int(q)][c]) for q in mot], dtype=np.int64)
            i, j = self.apply(idx, mc & 15, (mc >> 4) & 15)
            out.append((i, j))
        return out

    def exact_and_taps(self):
        return (self.frac >= 1.0 - 1e-9), None


# ------------------------------------------------------------------ policy
class Policy(nn.Module):
    def __init__(self, feat_dim, nwires, K):
        super().__init__()
        self.K = max(1, K)
        H = 64
        self.body = nn.Sequential(nn.Linear(feat_dim, H), nn.Tanh(), nn.Linear(H, H), nn.Tanh())
        self.route = nn.Linear(H, 3)
        self.op = nn.Linear(H, OPS)
        self.wa = nn.Linear(H, nwires)
        self.wb = nn.Linear(H, nwires)
        self.mot = nn.Linear(H, self.K)
        self.value = nn.Linear(H, 1)

    def forward(self, x):
        h = self.body(x)
        return dict(route=self.route(h), op=self.op(h), a=self.wa(h), b=self.wb(h),
                    mot=self.mot(h), value=self.value(h).squeeze(1))


def replay_metrics(traj, arena, n):
    """Engine-semantics replay: (effective units, depth, taps)."""
    gates = []
    for (op, a, b) in traj:
        if arena == 1:
            avail = n + 2 + len(gates)
            a, b = a % avail, b % avail
        gates.append((op, a, b))
    if arena == 1:
        return None  # taps handled by caller
    dep = [0] * n
    for (_, i, j) in gates:
        i, j = i % n, j % n
        if i == j:
            continue
        if i > j:
            i, j = j, i
        d = max(dep[i], dep[j]) + 1
        dep[i] = d
        dep[j] = d
    return len(gates), max(dep), None


def replay_p1(traj, n, taps):
    gates = []
    for (op, a, b) in traj:
        avail = n + 2 + len(gates)
        gates.append((op, a % avail, b % avail))
    L = len(gates)
    need = set()
    stack = list(taps)
    while stack:
        w = stack.pop()
        if w < n + 2:
            continue
        gi = w - (n + 2)
        if gi in need or gi >= L:
            continue
        need.add(gi)
        stack.append(gates[gi][1])
        stack.append(gates[gi][2])
    dep = [0] * (n + 2 + L)
    for k, (op, a, b) in enumerate(gates):
        dep[n + 2 + k] = max(dep[a], dep[b]) + 1
    dmax = max([dep[n + 2 + k] for k in need], default=0)
    return len(need), dmax, taps


# ------------------------------------------------------------------ prior
def build_prior(kind, arena, tgt_train, phase1, K, rng):
    seqs, motifs = [], []
    if kind == "A":
        ph = json.load(open(phase1))
        motifs = [m["c"] for m in ph.get("motifs", [])][:K]
        seqs = [list(g) for g in ph.get("museum", [])]
        for it in ph.get("instances", {}).values():
            g = it.get("genome")
            if g:
                seqs.append(list(g[3:] if arena == 1 else g[1:]))
    elif kind == "B3":
        for it in tgt_train:
            if arena == 1:
                seqs.append([int(op | (a << 3) | (b << 8)) for (op, a, b) in it["gates"]][:16])
            else:
                seqs.append([int(a | (b << 4)) for (a, b) in [(0, 1), (2, 3), (4, 5), (6, 7),
                                                              (0, 2), (1, 3), (4, 6), (5, 7)]])
        seen = set()
        for s in seqs:
            for k in range(max(0, len(s) - 3)):
                key = tuple(x & 0x1FFF for x in s[k:k + 4])
                if key not in seen:
                    seen.add(key)
                    motifs.append(list(s[k:k + 4]))
        motifs = motifs[:K]
    elif kind == "C":
        n = tgt_train[0].get("n", 8)
        N = tgt_train[0].get("N", 8)
        for _ in range(96):
            L = 8 + rng.randint(0, 5)
            s = []
            for k in range(L):
                if arena == 1:
                    avail = n + 2 + k
                    s.append(int(rng.randint(0, 5) | (rng.randint(0, avail) << 3) | (rng.randint(0, avail) << 8)))
                else:
                    s.append(int(rng.randint(0, N) | (rng.randint(0, N) << 4)))
            seqs.append(s)
            for k in range(max(0, len(s) - 3)):
                motifs.append(list(s[k:k + 4]))
        motifs = motifs[:K]
    return seqs, motifs


# ------------------------------------------------------------------ imitation
def bc_batches(seqs, arena, n, maxlen, nb=48, batch=24, seed=0):
    """Pre-build imitation batches once (env rollouts are the expensive part)."""
    rng = np.random.RandomState(seed)
    out = []
    for _ in range(nb):
        idxs = rng.randint(0, len(seqs), size=min(batch, len(seqs)))
        X, Yop, Ya, Yb = [], [], [], []
        for si in idxs:
            s = list(seqs[si])[:maxlen]
            env = P1Env(n, 2, [0, 0], maxlen) if arena == 1 else P2Env(n, maxlen)
            env.reset(1)
            for k, c in enumerate(s):
                X.append(env.features()[0])
                if arena == 1:
                    op = c & 7
                    op = op if op <= 4 else 0
                    Yop.append(op)
                    Ya.append(((c >> 3) & 31) % (n + 2 + k))
                    Yb.append(((c >> 8) & 31) % (n + 2 + k))
                    env.apply(np.array([0]), np.array([op]), np.array([Ya[-1]]), np.array([Yb[-1]]))
                else:
                    i, j = (c & 15) % n, ((c >> 4) & 15) % n
                    Yop.append(0)
                    Ya.append(i)
                    Yb.append(j)
                    env.apply(np.array([0]), np.array([i]), np.array([j]))
        if X:
            out.append((torch.stack(X), torch.tensor(Yop), torch.tensor(Ya), torch.tensor(Yb)))
    return out


def behaviour_clone(pol, batches, log=None):
    if not batches:
        return
    opt = torch.optim.Adam(pol.parameters(), lr=3e-3)
    ce = nn.CrossEntropyLoss()
    for st, (X, Yop, Ya, Yb) in enumerate(batches):
        out = pol(X)
        loss = ce(out["route"], torch.zeros(len(Ya), dtype=torch.int64)) + ce(out["a"], Ya) + ce(out["b"], Yb)
        if out["op"] is not None and Yop.abs().sum() >= 0:
            loss = loss + ce(out["op"], Yop)
        opt.zero_grad()
        loss.backward()
        torch.nn.utils.clip_grad_norm_(pol.parameters(), 1.0)
        opt.step()
        if log is not None and st % max(1, len(batches) // 4) == 0:
            log.append(dict(kind="bc", step=st, loss=round(float(loss.item()), 4)))


# ------------------------------------------------------------------ RL
def train(pol, env, arena, budget, B, lr, ent, seed, log, maxlen):
    opt = torch.optim.Adam(pol.parameters(), lr=lr)
    torch.manual_seed(seed)
    evals, upd = 0, 0
    best = dict(fit=-1e9, genome=None, units=None, exact=False, depth=None, _rank=(-1, -1.0, -1e9))
    while evals < budget:
        env.reset(B)
        traj = [[] for _ in range(B)]
        logps, vals, ents = [], [], []
        alive = np.ones(B, dtype=bool)
        for step in range(maxlen):
            if not alive.any():
                break
            idx = np.nonzero(alive)[0]
            idxt = torch.from_numpy(idx)
            out = pol(env.features()[idx])
            lr_ = torch.log_softmax(out["route"], dim=1)
            lr_ = lr_.clone()
            lr_[:, 2] = -1e9                       # fixed-length episodes: STOP disabled
            if not env.motifs:
                lr_[:, 1] = -1e9
            route = torch.distributions.Categorical(logits=lr_).sample()
            lp = lr_.gather(1, route[:, None]).squeeze(1)

            def pick(logits):
                l = torch.log_softmax(logits, dim=1)
                k = torch.distributions.Categorical(logits=l).sample()
                return k, l.gather(1, k[:, None]).squeeze(1)

            op, lop = pick(out["op"])
            a, la = pick(out["a"])
            b, lb = pick(out["b"])
            lp = lp + lop + la + lb
            if env.motifs:
                mot, lmot = pick(out["mot"])
                lp = lp + lmot * (route == 1).float()
            else:
                mot = torch.zeros(idxt.numel(), dtype=torch.int64)
            logps.append((idxt, lp))
            vals.append((idxt, out["value"]))
            ents.append(-(torch.softmax(out["route"], 1) * torch.log_softmax(out["route"], 1)).sum(1).mean())

            rt = route.numpy()
            can_gate = env.len[idx] < maxlen
            can_motif = env.len[idx] <= maxlen - 4
            dead = idx[((rt == 0) & ~can_gate) | ((rt == 1) & ~can_motif)]
            if dead.size:
                alive[dead] = False
            gm = (rt == 0) & can_gate
            rop = op[gm].numpy()
            ra = a[gm].numpy()
            rb = b[gm].numpy()
            gi = idx[gm]
            if arena == 1:
                aa, bb = env.apply(gi, rop, ra, rb)
                for q, row in enumerate(gi.tolist()):
                    traj[row].append((int(rop[q]), int(aa[q]), int(bb[q])))
            else:
                ii, jj = env.apply(gi, ra, rb)
                for q, row in enumerate(gi.tolist()):
                    traj[row].append((0, int(ii[q]), int(jj[q])))
            mi = idx[(rt == 1) & can_motif]
            if mi.size:
                spl = env.act_motif(mi, mot[(rt == 1) & can_motif].numpy())
                for q, row in enumerate(mi.tolist()):
                    for c in range(4):
                        if arena == 1:
                            traj[row].append((int(spl[c][0][q]), int(spl[c][1][q]), int(spl[c][2][q])))
                        else:
                            traj[row].append((0, int(spl[c][0][q]), int(spl[c][1][q])))
            alive[idx[rt == 2]] = False
        evals += B
        exact, taps = env.exact_and_taps()
        if arena == 1:
            agree = 1.0 - env.best.mean(axis=1) / float(env.nrows)      # partial credit (bit agreement)
            reward = agree.astype(np.float32) - 0.005 * env.len.astype(np.float32)
        else:
            reward = env.frac.astype(np.float32) - 0.003 * env.len.astype(np.float32)
        best_roll = float(reward.max())
        if best_roll > best["fit"]:
            best["fit"] = best_roll
        vsum = torch.zeros(B)
        for idx, v in vals:
            vsum[idx] = v.detach()
        adv = torch.from_numpy(reward) - vsum
        adv = (adv - adv.mean()) / (adv.std() + 1e-6)
        loss = torch.zeros(())
        for idx, lp in logps:
            if idx.numel():
                loss = loss + (-(lp * adv[idx]).mean()) / len(logps)
        loss = loss + 0.5 * ((vsum - torch.from_numpy(reward)) ** 2).mean()
        loss = loss - ent * torch.stack(ents).mean()
        opt.zero_grad()
        loss.backward()
        torch.nn.utils.clip_grad_norm_(pol.parameters(), 1.0)
        opt.step()
        upd += 1
        # ---- best-candidate tracking (approximate candidates included: needed for the
        #      continuously-scored held-out metric; every genome is re-scored independently)
        if arena == 1:
            sc = agree
        else:
            sc = env.frac
        order = np.argsort(-np.asarray(sc))[:4]
        for row in order.tolist():
            row = int(row)
            if arena == 1:
                taps_r = [int(t[row]) for t in taps]
                eff, dep, taps_r = replay_p1(traj[row], env.n, taps_r)
                cods = [int(op_ | (a_ << 3) | (b_ << 8)) for (op_, a_, b_) in traj[row]]
                genome = [len(cods)] + taps_r + cods
            else:
                eff, dep, _ = replay_metrics(traj[row], 2, env.N)
                cods = [int(i_ | (j_ << 4)) for (_, i_, j_) in traj[row]]
                genome = [len(cods)] + cods
            cand = (1 if bool(exact[row]) else 0, float(sc[row]), -0.02 * eff - 0.005 * dep)
            if cand > best.get("_rank", (-1, -1, -1)):
                best["_rank"] = cand
                best.update(fit=float(sc[row]) - 0.02 * eff - 0.005 * dep, genome=genome,
                            units=eff, exact=bool(exact[row]), depth=dep)
        if exact.any():
            for row in np.nonzero(exact)[0].tolist():
                if arena == 1:
                    taps_r = [int(t[row]) for t in taps]
                    eff, dep, taps_r = replay_p1(traj[row], env.n, taps_r)
                    cods = [int(op_ | (a_ << 3) | (b_ << 8)) for (op_, a_, b_) in traj[row]]
                    genome = [len(cods)] + taps_r + cods
                else:
                    eff, dep, _ = replay_metrics(traj[row], 2, env.N)
                    cods = [int(i_ | (j_ << 4)) for (_, i_, j_) in traj[row]]
                    genome = [len(cods)] + cods
                fit = 1.0 - 0.02 * eff - 0.005 * dep
                if fit > best["fit"]:
                    best.update(fit=fit, genome=genome, units=eff, exact=True, depth=dep)
        if log is not None and upd % 50 == 0:
            log.append(dict(kind="rl", evals=evals, mean_reward=round(float(reward.mean()), 4),
                            mean_len=round(float(env.len.mean()), 2),
                            best_fit=round(best["fit"], 4), exact_hits=int(exact.sum())))
    return best, evals


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--arm", required=True)
    ap.add_argument("--arena", type=int, required=True)
    ap.add_argument("--targets", required=True)
    ap.add_argument("--targets-json", required=True)
    ap.add_argument("--instances", required=True)
    ap.add_argument("--budget", type=int, required=True)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--prior", default=None)
    ap.add_argument("--bc-steps", type=int, default=60)
    ap.add_argument("--lr", type=float, default=3e-3)
    ap.add_argument("--ent", type=float, default=0.01)
    ap.add_argument("--B", type=int, default=1024)
    ap.add_argument("--t0", type=float, default=0.0)
    ap.add_argument("--train-instances", default="")
    ap.add_argument("--train-budget", type=int, default=0)
    ap.add_argument("--out", required=True)
    ap.add_argument("--log", default=None)
    args = ap.parse_args()

    t0 = time.time()
    t1, t2 = load_targets(args.targets)
    tj = json.load(open(args.targets_json))
    torch.manual_seed(args.seed)
    np.random.seed(args.seed & 0x7FFFFFFF)
    log = []

    tgt_train = tj["P1"][:6] if args.arena == 1 else tj["P2"][:1]
    if args.arm == "B1":
        seqs, motifs = [], []
    else:
        seqs, motifs = build_prior(args.arm, args.arena, tgt_train, args.prior, 32,
                                   np.random.RandomState(args.seed))
    # BC batches built once per run (shared by all held-out instances)
    batches = []
    first = args.instances.split(",")[0]
    if args.arm != "B1" and seqs:
        n0 = ([x for x in t1 if x["id"] == (args.train_instances.split(",")[0] if args.train_instances else first)]
              if args.arena == 1 else
              [x for x in t2 if x["id"] == (args.train_instances.split(",")[0] if args.train_instances else first)])[0]
        maxlen0 = 10 if args.arena == 1 else 32
        nfor0 = n0["n"] if args.arena == 1 else n0["N"]
        batches = bc_batches(seqs, args.arena, nfor0, maxlen0, nb=args.bc_steps, seed=args.seed)

    results, total = {}, 0
    # ---- Phase 1 (neural arms B1/B3/C): matched evaluation budget on the TRAIN pool
    pol0 = None
    if args.train_budget > 0 and args.train_instances:
        tr = args.train_instances.split(",")
        per = max(1, args.train_budget // len(tr))
        # build a policy on the first train instance's shape and reuse it
        it0 = ([x for x in t1 if x["id"] == tr[0]] if args.arena == 1 else [x for x in t2 if x["id"] == tr[0]])[0]
        env0 = (P1Env(it0["n"], it0["m"], it0["masks"], maxlen=10, motifs=motifs) if args.arena == 1
                else P2Env(it0["N"], maxcomp=max(21, it0["cbudget"]), motifs=motifs))
        pol0 = Policy(env0.feat_dim, env0.W if args.arena == 1 else env0.N, env0.K)
        if batches:
            behaviour_clone(pol0, batches, log)
        for inst_t in tr:
            if args.arena == 1:
                itx = [x for x in t1 if x["id"] == inst_t][0]
                envx = P1Env(itx["n"], itx["m"], itx["masks"], maxlen=10, motifs=motifs)
                mt, nwx = 10, itx["n"]
            else:
                itx = [x for x in t2 if x["id"] == inst_t][0]
                envx = P2Env(itx["N"], maxcomp=itx["cbudget"], motifs=motifs)
                mt, nwx = itx["cbudget"], itx["N"]
            _, ev = train(pol0, envx, args.arena, per, args.B, args.lr, args.ent,
                          (args.seed + abs(hash(inst_t)) % 997) & 0x7FFFFFFF, log, mt)
            total += ev
        log.append(dict(kind="phase1_done", evals=total))
    # ---- Phase 2 (held-out)
    for inst in args.instances.split(","):
        if args.arena == 1:
            it = [x for x in t1 if x["id"] == inst][0]
            env = P1Env(it["n"], it["m"], it["masks"], maxlen=10, motifs=motifs)
            maxlen, nw, gb = 10, it["n"], it["gbudget"]
        else:
            it = [x for x in t2 if x["id"] == inst][0]
            env = P2Env(it["N"], maxcomp=it["cbudget"], motifs=motifs)
            maxlen, nw, gb = it["cbudget"], it["N"], it["cbudget"]
        if pol0 is not None:
            pol = Policy(env.feat_dim, env.W if args.arena == 1 else env.N, env.K)
            sd0, sd = pol0.state_dict(), pol.state_dict()
            for k in sd:
                if sd[k].shape == sd0[k].shape:
                    sd[k] = sd0[k]
            pol.load_state_dict(sd)
        else:
            pol = Policy(env.feat_dim, env.W if args.arena == 1 else env.N, env.K)
            if batches:
                behaviour_clone(pol, batches, log)
        best, ev = train(pol, env, args.arena, args.budget, args.B, args.lr, args.ent,
                         (args.seed * 7919 + abs(hash(inst)) % 1000) & 0x7FFFFFFF, log, maxlen)
        total += ev
        results[inst] = dict(best_fit=best["fit"], correct=best["exact"], units=best["units"],
                             budget=gb,
                             solved=bool(best["exact"] and best["units"] is not None and best["units"] <= gb),
                             genome=best["genome"], depth=best.get("depth"))
    out = dict(arm=args.arm, arena=args.arena, seed=args.seed, evals=total,
               wall=time.time() - (args.t0 or t0),
               mech=dict(bc_sequences=len(seqs), motifs=len(motifs), B=args.B, lr=args.lr,
                         ent=args.ent, bc_steps=args.bc_steps),
               instances=results, log=log[-30:])
    json.dump(out, open(args.out, "w"))
    if args.log:
        json.dump(log, open(args.log, "w"))


if __name__ == "__main__":
    main()
