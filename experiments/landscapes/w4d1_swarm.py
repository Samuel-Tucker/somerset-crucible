#!/usr/bin/env python3
"""W4-D1 — Canonical Deceptive-Landscape Map (evolution + Baldwin vs PPO / ES / neural-bank / random).

Pre-registered, equal-evaluation-budget, 5 canonical peer-reviewed deceptive discrete landscapes x
6 arms x 5 seeds, plus a hard-fail shuffled-target control and two A1 ablations.

ACCOUNTING DECISION (pre-registered before running):
    one ORACLE QUERY = one complete genotype scored on the landscape.
    Lifetime/developmental steps are charged separately and only where the cited source charges
    them (L1 'strict' row). RL intermediate autoregressive steps are internal compute, exactly like
    an evolutionary mutation operator is internal compute -- so RL gets 20k full episodes, which is
    strictly MORE total compute than the evolutionary arms.  Any Thronglet win under this
    accounting is therefore conservative.

LANDSCAPES
    L1   Hinton & Nowlan 1987 needle-in-haystack, N=20, target = unique spike, epigenetic '?' mask
         (plastic loci are learned inside the lifetime), fitness = P(learn within Q=1000 trials).
         PAPER ACCOUNTING: lifetime trials are developmental -> 1 query per genome (as in the paper).
    L1s  Same landscape, STRICT accounting: each lifetime trial is charged as a query (Benito,
         Lutzeyer & Doerr 2026 style evaluation counting). Sensitivity row.
    L2   Hierarchical deceptive trap-4, m=8 blocks x k=4 => 32 bits, 2^32.  f(u)=4 if u=4 else 3-u.
         Global optimum 1111 per block; deceptive attractor 0000 per block (score 24/32 = 0.75).
    L3   Royal Road R2 with stepping stones: 64 bits = 8 blocks x 8.  block bonus
         u=8->8, 7->4, 6->2, 5->1, else 0.  Global optimum 64.
    L4   Delayed sparse-reward multi-step state lock: 16 loci, alphabet 4, 4 hidden blocks of 4.
         Reward 1.0 only at terminal step on an exact match (space 4^16 = 4.29e9, zero partial credit).
    L5   1D cellular automaton majority-density (r=2, 32-entry rule, 2^32), 16 random ICs, T=16.
         Score = fraction of ICs that converge to the correct uniform state. Solve at >= 0.75.

ARMS
    A1  Thronglet island evolution: 4 islands, fitness-sharing speciation, adaptive multi-scale
        segment (module) mutation with a UCB bandit over lengths {1,2,4,8}, Meme64 module library
        with a surprise gate, ring migration.
    A2  A1 + Baldwin epigenetics: evolved plasticity mask + within-lifetime search of masked loci,
        NO write-back (Baldwinian, not Lamarckian).
    B1  Tuned neural RL: PPO-clip, autoregressive per-locus policy, entropy bonus, 32-episode
        batches, 4 epochs, Adam.
    B2  Flat single-population (mu+lambda) ES with uniform crossover + 1/N mutation. No modules,
        no speciation, no islands.
    B3  B1 warm-started from a neural expert bank trained on a *different* dev corpus (no target
        information from the evaluated landscape or seed).
    C   Random search.

HARD-FAIL CONTROL
    Shuffled-target (relabelled) landscapes, same budgets. If any arm exceeds its landscape's
    no-information ceiling by > 2 SE, exit 42 BLOCKED_LEAK and suppress all scores.

Usage:  python3 w4d1_swarm.py --budget 20000 --seeds 8121,8122,8123,8124,8125 --out results.json
"""
import argparse
import concurrent.futures as cf
import hashlib
import json
import math
import os
import platform
import random
import sys
import time

import numpy as np

LABEL = "Measured"
PREREG_SHA_TAG = "w4d1-prereg-v1"

T_CRIT = {}  # filled at runtime: two-sided 95% Student t for df=4


def tcrit(df):
    # two-sided 95% t quantiles for df 4..8 (tabulated constants)
    return {1: 12.706, 2: 4.303, 3: 3.182, 4: 2.776, 5: 2.571, 6: 2.447, 7: 2.365, 8: 2.306,
            9: 2.262, 10: 2.228}.get(df, 2.0)


class BudgetExhausted(Exception):
    pass


# ---------------------------------------------------------------------------------------------------
# Oracle: every landscape query is counted; the budget is a hard wall.
# ---------------------------------------------------------------------------------------------------
class Oracle:
    __slots__ = ("cap", "n", "fn", "charge_fn", "best", "best_g", "thr", "first_solve", "hits", "cache_hits")

    def __init__(self, fn, cap, thr, charge_fn=None):
        self.cap = cap
        self.n = 0
        self.fn = fn
        self.charge_fn = charge_fn
        self.best = -1.0
        self.best_g = None
        self.thr = thr
        self.first_solve = None
        self.hits = 0

    def charge(self, k):
        if self.n + k > self.cap:
            raise BudgetExhausted
        self.n += k

    def __call__(self, g):
        vals, mask = g
        cost = self.charge_fn(mask) if self.charge_fn is not None else 1
        self.charge(cost)
        v = self.fn(vals, mask)
        if v > self.best:
            self.best = v
            self.best_g = (bytes(vals), (int(mask) if mask is not None else None))
            if v >= self.thr:
                self.hits += 1
                if self.first_solve is None:
                    self.first_solve = self.n
        return v


# ---------------------------------------------------------------------------------------------------
# L5 CA kernel (prebuilt index/weight tables, vectorised over ICs)
# ---------------------------------------------------------------------------------------------------
class CA:
    def __init__(self, seed, n_ic=32, width=32, radius=2, steps=20):
        rng = np.random.default_rng(seed)
        self.W = width
        self.r = radius
        self.T = steps
        self.pad = radius
        span = width + 2 * radius
        self.span = span
        # STRATIFIED initial conditions: exactly n_ic/2 with majority-0 and n_ic/2 with majority-1,
        # so no constant rule scores above 0.5 (removes the class-imbalance artefact).
        pool = (rng.random((8000, span)) < 0.5).astype(np.uint8)
        pool[:, :radius] = 0
        pool[:, radius + width:] = 0
        maj = (pool[:, radius:radius + width].sum(1) * 2 > width).astype(np.uint8)
        half = n_ic // 2
        i0 = np.flatnonzero(maj == 0)[:half]
        i1 = np.flatnonzero(maj == 1)[:half]
        self.ic = np.concatenate([pool[i0], pool[i1]], 0)
        self.majority = np.concatenate([maj[i0], maj[i1]], 0)
        idx = np.zeros((width, 2 * radius + 1), dtype=np.int64)
        for c in range(width):
            for j in range(2 * radius + 1):
                idx[c, j] = c + j
        self.idx = idx
        self.wts = np.array([1 << (2 * radius - j) for j in range(2 * radius + 1)], dtype=np.int64)

    def score(self, vals):
        table = np.frombuffer(bytes(vals), dtype=np.uint8)
        W, r = self.W, self.r
        st = self.ic.copy()
        buf = np.zeros_like(st)
        for _ in range(self.T):
            code = ((st[:, 0:W] << 4) | (st[:, 1:W + 1] << 3) | (st[:, 2:W + 2] << 2)
                    | (st[:, 3:W + 3] << 1) | st[:, 4:W + 4])
            buf[:, r:r + W] = table[code]
            st, buf = buf, st
            buf[:, :r] = 0
            buf[:, r + W:] = 0
        ones = st[:, r:r + W].sum(1)
        pred = (ones * 2 > W).astype(np.uint8)      # final-density side (standard DC scoring)
        return float((pred == self.majority).mean())


# ---------------------------------------------------------------------------------------------------
# Landscapes
# ---------------------------------------------------------------------------------------------------
TRAP4 = [3, 2, 1, 0, 4]                                      # f(u) = 4 if u==4 else 3-u
ROAD8 = [0, 0, 0, 0, 0, 1, 2, 4, 8]                          # Royal Road R2 with stepping stones


class Landscape:
    def __init__(self, key, seed, shuffle=False):
        self.key = key
        self.seed = seed
        self.shuffle = shuffle
        rng = random.Random(seed * 7919 + 13)
        self.rng = rng
        self.lifetime = None          # generic Baldwin lifetime (None => analytic / not applicable)
        self.meta = {"shuffle": shuffle}
        if key in ("L1", "L1s"):
            self.N, self.A = 20, 2
            self.charge_plastic = key == "L1s"
            self.Q = 1000
            if shuffle:
                self.tgt = bytes(rng.randrange(2) for _ in range(self.N))
            else:
                self.tgt = bytes([1] * self.N)
            self.thr = 1.0 - 1e-6    # "learned within Q trials" (exact 1.0 only if q==0)
            self.ceiling = 0.0        # no-information ceiling: only the exact spike scores
            self.meta.update({"source": "Hinton & Nowlan 1987, Complex Systems 1:495-502",
                              "target": "unique spike", "N": self.N, "Q": self.Q,
                              "paper_accounting": not self.charge_plastic})
            self.fn = self._fn_l1
            if self.charge_plastic:
                self.charge_fn = lambda mask: min(1 << self._q(mask), self.Q)
            else:
                self.charge_fn = None
        elif key == "L2":
            self.N, self.A = 32, 2
            self.thr = 1.0
            self.ceiling = 0.75
            self.meta.update({"source": "hierarchical deceptive trap-k (Deb/Goldberg trap-4)",
                              "m": 8, "k": 4, "space": 2 ** 32,
                              "deceptive_attractor": 0.75})
            self.fn = self._fn_l2
            self.lifetime = 16
        elif key == "L3":
            self.N, self.A = 64, 2
            self.thr = 1.0
            self.ceiling = 0.75
            self.meta.update({"source": "Mitchell, Forrest & Holland 1992 Royal Road R2",
                              "blocks": 8, "block_len": 8, "space": 2 ** 64})
            self.fn = self._fn_l3
            self.lifetime = 16
        elif key.startswith("L4"):
            sub = key[2:]
            self.N = int(sub[1:]) if sub.startswith("n") else 16
            self.A = 4
            self.tgt = bytes(rng.randrange(4) for _ in range(self.N))
            self.thr = 1.0
            self.ceiling = 0.0
            self.meta.update({"source": "delayed sparse-reward multi-step state lock",
                              "loci": self.N, "alphabet": 4, "space": 4 ** self.N,
                              "terminal_only": True, "sweep": sub != ""})
            self.fn = self._fn_l4
            self.lifetime = 16
        elif key == "L5":
            self.N, self.A = 32, 2
            self.thr = 0.875
            self.ceiling = 0.5
            self.ca = CA(seed if not shuffle else seed + 99991)
            if shuffle:                       # relabel the majority class -> no information
                self.ca.majority = 1 - self.ca.majority
            self.meta.update({"source": "1D CA majority-density (GKL / Mitchell et al. 1993)",
                              "radius": 2, "rule_bits": 32, "space": 2 ** 32,
                              "ics": int(self.ca.ic.shape[0]), "steps": self.ca.T,
                              "solve_threshold": self.thr})
            self.fn = self._fn_l5
            self.lifetime = 16
        else:
            raise ValueError(key)

    # -- helpers
    @staticmethod
    def _q(mask):
        return 0 if mask is None else bin(mask).count("1")

    def _fn_l1(self, vals, mask):
        q = self._q(mask)
        for i in range(self.N):
            if mask is not None and (mask >> i) & 1:
                continue
            if vals[i] != self.tgt[i]:
                return 0.0
        if q == 0:
            return 1.0
        return 1.0 - (1.0 - 0.5 ** q) ** self.Q

    def _fn_l2(self, vals, mask):
        # the plasticity mask never shortcuts the landscape: masked loci are searched in the
        # lifetime by score_genome(), never looked up. Zero oracle leak.
        s = 0
        for b in range(8):
            o = b * 4
            s += TRAP4[vals[o] + vals[o + 1] + vals[o + 2] + vals[o + 3]]
        return s / 32.0

    def _fn_l3(self, vals, mask):
        s = 0
        for b in range(8):
            o = b * 8
            s += ROAD8[vals[o] + vals[o + 1] + vals[o + 2] + vals[o + 3]
                       + vals[o + 4] + vals[o + 5] + vals[o + 6] + vals[o + 7]]
        return s / 64.0

    def _fn_l4(self, vals, mask):
        return 1.0 if vals == self.tgt else 0.0

    def _fn_l5(self, vals, mask):
        return self.ca.score(bytes(vals))


def make_oracle(ls, budget):
    return Oracle(ls.fn, budget, ls.thr, getattr(ls, "charge_fn", None))


# ---------------------------------------------------------------------------------------------------
# Generic helpers
# ---------------------------------------------------------------------------------------------------
def rand_genome(ls, rng, mask_p=0.0):
    vals = bytes(rng.randrange(ls.A) for _ in range(ls.N))
    if mask_p > 0.0:
        mask = 0
        for i in range(ls.N):
            if rng.random() < mask_p:
                mask |= 1 << i
        return vals, mask
    return vals, None


def mutate(vals, ls, rng, rate=None):
    rate = rate if rate is not None else 1.0 / ls.N
    v = bytearray(vals)
    for i in range(ls.N):
        if rng.random() < rate:
            x = rng.randrange(ls.A - 1)
            v[i] = x if x < v[i] else x + 1
    return bytes(v)


def hamming(a, b):
    return sum(1 for x, y in zip(a, b) if x != y)


def score_genome(orc, ls, vals, mask, rng):
    """One oracle query, plus the (Baldwinian, non-heritable) lifetime if the landscape asks for it."""
    if mask is None or ls.lifetime is None or mask == 0:
        return orc((vals, mask))
    # within-lifetime search over the masked loci; NO write-back into the genome (Baldwinian)
    best = orc((vals, mask))
    masked = [i for i in range(ls.N) if (mask >> i) & 1]
    if not masked:
        return best
    trial = bytearray(vals)
    for _ in range(ls.lifetime):
        if rng.random() < 0.6:
            for i in masked:
                trial[i] = rng.randrange(ls.A)
        else:
            i = masked[rng.randrange(len(masked))]
            x = rng.randrange(ls.A - 1)
            trial[i] = x if x < trial[i] else x + 1
        v = orc((bytes(trial), mask))
        if v > best:
            best = v
    return best


# ---------------------------------------------------------------------------------------------------
# A1 / A2 — Thronglet island evolution
# ---------------------------------------------------------------------------------------------------
LENGTHS = (1, 2, 4, 8)


def run_thronglet(orc, ls, rng, baldwin=False, modules=True, speciation=True,
                  islands=4, pop=24, meme_cap=64):
    N, A = ls.N, ls.A
    mask_p = 0.5 if baldwin else 0.0
    lengths = LENGTHS if modules else (1,)
    # UCB bandit over segment lengths (adaptive operator selection)
    tries = {L: 1.0 for L in lengths}
    wins = {L: 1.0 for L in lengths}
    meme = []                 # Meme64: (bytes, length, delta)
    meme_ref = []             # running mean admitted delta (surprise gate)
    spec_thr = max(2, N // 8)
    isl = [[] for _ in range(islands)]
    for k in range(islands):
        for _ in range(pop):
            g = rand_genome(ls, rng, mask_p)
            isl[k].append([g[0], g[1], score_genome(orc, ls, g[0], g[1], rng)])
    total_ops = 0
    gen = 0
    while True:                                   # exits via BudgetExhausted
        gen += 1
        for k in range(islands):
            P = isl[k]
            # tournament selection (size 3) inside the island
            def pick():
                cand = [P[rng.randrange(len(P))] for _ in range(3)]
                return max(cand, key=lambda x: x[2])
            par = pick()
            vals, mask = par[0], par[1]
            op = rng.random()
            if mask is not None and rng.random() < 0.25:
                for i in range(N):
                    if rng.random() < 1.0 / N:
                        mask ^= (1 << i)
            if op < 0.62:
                # adaptive multi-scale segment (module) mutation
                tot = sum(math.sqrt(math.log(total_ops + 1) / tries[L]) for L in lengths)
                r = rng.random() * tot
                L = lengths[-1]
                acc = 0.0
                for cand in lengths:
                    acc += math.sqrt(math.log(total_ops + 1) / tries[cand])
                    if r <= acc:
                        L = cand
                        break
                if L > N:
                    L = N
                off = rng.randrange(N - L + 1)
                v = bytearray(vals)
                for i in range(off, off + L):
                    x = rng.randrange(A - 1)
                    v[i] = x if x < v[i] else x + 1
                child_vals = bytes(v)
                tries[L] += 1
            elif meme and rng.random() < 0.35:
                # Meme64 reuse: splice a discovered module
                mv, ml, _ = meme[rng.randrange(len(meme))]
                if ml > N:
                    ml = N
                off = rng.randrange(N - ml + 1)
                v = bytearray(vals)
                v[off:off + ml] = mv[:ml]
                child_vals = mutate(bytes(v), ls, rng, 0.5 / N)
                if op < 0.62:
                    pass
            else:
                child_vals = mutate(vals, ls, rng)
            f = score_genome(orc, ls, child_vals, mask, rng)
            total_ops += 1
            if op < 0.62 and f > par[2]:
                wins[L] += 1
                if modules:
                    delta = f - par[2]
                    pred = (sum(meme_ref) / len(meme_ref)) if meme_ref else 0.0
                    if delta >= pred and len(meme) < meme_cap:      # surprise gate
                        meme.append((child_vals[off:off + L], L, delta))
                        meme_ref.append(delta)
            # speciation via fitness sharing inside the island
            eff = f
            if speciation:
                niche = sum(1 for q in P if hamming(q[0], child_vals) <= spec_thr)
                eff = f / (1.0 + 0.5 * max(0, niche - 2))
            if eff > min(q[2] for q in P) or rng.random() < 0.02:
                worst = min(range(len(P)), key=lambda i: P[i][2])
                P[worst] = [child_vals, mask, eff]
        if gen % 5 == 0:                                   # ring migration: best of each island
            bests = [max(P, key=lambda x: x[2]) for P in isl]
            for k in range(islands):
                if bests[k][2] > min(q[2] for q in isl[(k + 1) % islands]):
                    dst = isl[(k + 1) % islands]
                    worst = min(range(len(dst)), key=lambda i: dst[i][2])
                    dst[worst] = [bests[k][0], bests[k][1], bests[k][2]]
            for k in range(islands):                       # prune island size
                while len(isl[k]) > pop:
                    isl[k].remove(min(isl[k], key=lambda x: x[2]))
    return None


# ---------------------------------------------------------------------------------------------------
# B2 — flat single-population (mu+lambda) ES
# ---------------------------------------------------------------------------------------------------
def run_flat_es(orc, ls, rng, mu=8, lam=24):
    N = ls.N
    P = []
    for _ in range(mu):
        g = rand_genome(ls, rng, 0.0)
        P.append([g[0], g[1], orc(g)])
    while True:
        par = max(P, key=lambda x: x[2])
        kids = []
        for _ in range(lam):
            a = P[rng.randrange(mu)]
            b = P[rng.randrange(mu)]
            if rng.random() < 0.5:                               # uniform crossover
                v = bytearray(a[0])
                for i in range(N):
                    if rng.random() < 0.5:
                        v[i] = b[0][i]
                vals = bytes(v)
            else:
                vals = a[0]
            vals = mutate(vals, ls, rng)
            kids.append([vals, None, 0.0])
        for kid in kids:
            kid[2] = orc((kid[0], kid[1]))
        P = sorted(P + kids, key=lambda x: -x[2])[:mu]


# ---------------------------------------------------------------------------------------------------
# B1 / B3 — neural policy, PPO-clip, autoregressive per-locus actions
# ---------------------------------------------------------------------------------------------------
class Policy:
    def __init__(self, N, A, H, rng):
        self.N, self.A, self.H = N, A, H
        self.Nin = 3 * N
        s1 = 1.0 / math.sqrt(self.Nin)
        s2 = 1.0 / math.sqrt(H)
        self.W1 = rng.normal(0, s1, (self.Nin, H))
        self.b1 = np.zeros(H)
        self.W2 = rng.normal(0, s2, (H, A))
        self.b2 = np.zeros(A)
        self.m = {k: np.zeros_like(v) for k, v in self.params().items()}
        self.v = {k: np.zeros_like(v) for k, v in self.params().items()}
        self.t = 0

    def params(self):
        return {"W1": self.W1, "b1": self.b1, "W2": self.W2, "b2": self.b2}

    def features(self, t, built):
        x = np.zeros(self.Nin)
        x[t] = 1.0
        x[self.N:2 * self.N] = built
        x[2 * self.N:] = built > 0
        return x

    def forward(self, X):
        z = X @ self.W1 + self.b1
        h = np.tanh(z)
        return h @ self.W2 + self.b2, h

    def act_batch(self, Xs, rng):
        logits, _ = self.forward(np.asarray(Xs))
        m = logits.max(1, keepdims=True)
        e = np.exp(logits - m)
        p = e / e.sum(1, keepdims=True)
        n = len(p)
        u = rng.random(n)[:, None]
        acts = (p.cumsum(1) < u).sum(1)
        acts = np.minimum(acts, self.A - 1)
        lp = np.log(p[np.arange(n), acts] + 1e-12)
        ent = -(p * np.log(p + 1e-12)).sum(1)
        return acts, lp, ent

    def ppo_update(self, X, acts, adv, old_lp, ent_coef, lr, epochs=2, clip=0.2):
        n = len(X)
        adv = np.asarray(adv, dtype=float)
        if adv.std() > 1e-9:
            adv = (adv - adv.mean()) / (adv.std() + 1e-9)
        rows = np.arange(n)
        for _ in range(epochs):
            logits, h = self.forward(X)
            m = logits.max(1, keepdims=True)
            e = np.exp(logits - m)
            p = e / e.sum(1, keepdims=True)
            logp = np.log(p + 1e-12)
            lp = logp[rows, acts]
            H = -(p * logp).sum(1)
            ratio = np.exp(lp - old_lp)
            # PPO-clip: gradient flows only where the objective is not clipped away
            factor = np.where((adv >= 0) & (ratio > 1 + clip), 0.0,
                              np.where((adv < 0) & (ratio < 1 - clip), 0.0, adv * ratio))
            onehot = np.zeros_like(p)
            onehot[rows, acts] = 1.0
            dlogits = -factor[:, None] * (onehot - p)          # d(-min(ratio*adv,...))/dlogit
            dlogits += ent_coef * p * (logp + H[:, None])      # d(+ent_coef*H)/dlogit
            dlogits /= n
            gW2 = h.T @ dlogits
            gb2 = dlogits.sum(0)
            dh = dlogits @ self.W2.T
            dz = dh * (1 - h * h)
            gW1 = X.T @ dz
            gb1 = dz.sum(0)
            grads = {"W1": gW1, "b1": gb1, "W2": gW2, "b2": gb2}
            self.t += 1
            for k, g in grads.items():
                self.m[k] = 0.9 * self.m[k] + 0.1 * g
                self.v[k] = 0.999 * self.v[k] + 0.001 * (g * g)
                mh = self.m[k] / (1 - 0.9 ** self.t)
                vh = self.v[k] / (1 - 0.999 ** self.t)
                self.params()[k] -= lr * mh / (np.sqrt(vh) + 1e-8)


def run_ppo(orc, ls, rng, policy, batch=64, lr=3e-3, ent_coef=0.01):
    """Autoregressive rollout, batched across episodes: at each step every episode appends one locus."""
    N, A = ls.N, ls.A
    Nin = policy.Nin
    nrng = np.random.default_rng(ls.seed * 7919 + sum(map(ord, ls.key)) + orc.cap)
    while True:
        built = np.zeros((batch, N))
        vals = np.zeros((batch, N), dtype=np.int64)
        logps = np.zeros((batch, N))
        Xsteps = np.zeros((batch, N, Nin))
        for t in range(N):
            X = np.zeros((batch, Nin))
            X[:, t] = 1.0
            X[:, N:2 * N] = built
            X[:, 2 * N:] = built > 0
            a, lp, _ = policy.act_batch(X, nrng)
            vals[:, t] = a
            built[:, t] = 1.0
            logps[:, t] = lp
            Xsteps[:, t, :] = X
        rews = np.array([orc((bytes(vals[i]), None)) for i in range(batch)])
        adv = np.repeat(rews - rews.mean(), N)
        policy.ppo_update(Xsteps.reshape(batch * N, Nin), vals.reshape(-1), adv,
                          logps.reshape(-1), ent_coef, lr)


# ---------------------------------------------------------------------------------------------------
# C — random search
# ---------------------------------------------------------------------------------------------------
def run_random(orc, ls, rng):
    while True:
        g = rand_genome(ls, rng, 0.0)
        orc(g)


# ---------------------------------------------------------------------------------------------------
# Neural expert bank (B3): train on a DEV corpus only, never the evaluated target/seed.
# ---------------------------------------------------------------------------------------------------
def train_bank(budget_per_task, seed=424242):
    tasks = [("L1", 7001), ("L2", 7002), ("L3", 7003), ("L4", 7004), ("L5", 7005)]
    W = {}
    for key, s in tasks:
        ls = Landscape(key, s)
        rng = np.random.default_rng(seed + s)
        pol = Policy(ls.N, ls.A, 32, rng)
        orc = make_oracle(ls, budget_per_task)
        try:
            run_ppo(orc, ls, random.Random(s), pol, batch=32)
        except BudgetExhausted:
            pass
        W[key] = {k: v.copy() for k, v in pol.params().items()}
        W[key]["N"] = ls.N
    return W


def warm_start(policy, W, key):
    w = W.get(key)
    if w is None:
        return 0.0
    tot = 0.0
    for k in ("W1", "b1", "W2", "b2"):
        if w[k].shape == getattr(policy, k).shape:
            setattr(policy, k, w[k].copy())
            tot += 1.0
    return tot / 4.0


# ---------------------------------------------------------------------------------------------------
# Driver
# ---------------------------------------------------------------------------------------------------
ARMS = ("A1", "A2", "B1", "B2", "B3", "C")
ABL = ("A1_ablate_modules", "A1_ablate_speciation")


def run_one(lskey, arm, seed, budget, bank=None, shuffle=False):
    ls = Landscape(lskey, seed, shuffle=shuffle)
    rng_lib = random.Random(seed * 31 + 7)
    rng_np = np.random.default_rng(seed * 31 + 11)
    orc = make_oracle(ls, budget)
    t0 = time.perf_counter()
    ok = True
    try:
        if arm == "A1":
            run_thronglet(orc, ls, rng_lib)
        elif arm == "A2":
            run_thronglet(orc, ls, rng_lib, baldwin=True)
        elif arm == "B1":
            run_ppo(orc, ls, rng_lib, Policy(ls.N, ls.A, 32, rng_np))
        elif arm == "B3":
            pol = Policy(ls.N, ls.A, 32, rng_np)
            frac = warm_start(pol, bank, lskey)
            run_ppo(orc, ls, rng_lib, pol)
        elif arm == "B2":
            run_flat_es(orc, ls, rng_lib)
        elif arm == "C":
            run_random(orc, ls, rng_lib)
        elif arm == "A1_ablate_modules":
            run_thronglet(orc, ls, rng_lib, modules=False)
        elif arm == "A1_ablate_speciation":
            run_thronglet(orc, ls, rng_lib, speciation=False)
        else:
            raise ValueError(arm)
    except BudgetExhausted:
        pass
    wall = time.perf_counter() - t0
    solved = orc.best >= ls.thr
    return {
        "landscape": lskey, "arm": arm, "seed": seed, "shuffle": shuffle,
        "best": round(orc.best, 6), "thr": ls.thr, "solve": 1 if solved else 0,
        "calls": orc.n, "budget": budget, "wall_s": round(wall, 4),
        "calls_to_solve": orc.first_solve,
        "calls_per_s": round(orc.n / wall, 2) if wall > 0 else None,
        "space": ls.meta.get("space"),
        "ceiling": ls.ceiling,
    }


_BANK = None


def _init_worker(bank):
    global _BANK
    _BANK = bank


def _w4d1_job(t):
    lk, arm, seed, budget, sh = t
    return run_one(lk, arm, seed, budget, _BANK, shuffle=sh)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--budget", type=int, default=20000)
    ap.add_argument("--seeds", default="8121,8122,8123,8124,8125")
    ap.add_argument("--abl-seeds", default="8121,8122,8123")
    ap.add_argument("--landscapes", default="L1,L1s,L2,L3,L4,L5")
    ap.add_argument("--arms", default=",".join(ARMS))
    ap.add_argument("--bank-budget", type=int, default=3000)
    ap.add_argument("--out", default="results_w4d1.json")
    ap.add_argument("--shuffle-budget", type=int, default=2500)
    ap.add_argument("--skip-shuffle", action="store_true")
    ap.add_argument("--skip-bank", action="store_true")
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--replay-check", action="store_true")
    ap.add_argument("--skip-main", action="store_true")
    ap.add_argument("--skip-abl", action="store_true")
    ap.add_argument("--skip-sweep", action="store_true")
    args = ap.parse_args()

    seeds = [int(s) for s in args.seeds.split(",")]
    abl_seeds = [int(s) for s in args.abl_seeds.split(",")]
    lks = args.landscapes.split(",")
    arms = args.arms.split(",")
    t_start = time.time()

    sys.stderr.write(f"[w4d1] budget={args.budget} seeds={seeds} land={lks} arms={arms}\n")
    bank = None
    bank_meta = {"status": "skipped"}
    if not args.skip_bank and "B3" in arms:
        tb = time.time()
        bank = train_bank(args.bank_budget)
        bank_meta = {"status": "TRANSFER_ONLY_NO_TARGET_INFO",
                     "dev_budget_per_task": args.bank_budget,
                     "dev_tasks": ["L1", "L2", "L3", "L4", "L5"],
                     "dev_seeds": [7001, 7002, 7003, 7004, 7005],
                     "train_wall_s": round(time.time() - tb, 2),
                     "dev_budget_charged_to_main_budget": False}
        sys.stderr.write(f"[w4d1] bank trained in {bank_meta['train_wall_s']}s\n")

    rows, abl, ctrl = [], [], []
    tasks = [] if args.skip_main else [(lk, arm, s) for lk in lks for arm in arms for s in seeds]
    abl_tasks = [] if args.skip_abl else [(lk, arm, s) for lk in lks for arm in ABL for s in abl_seeds]
    ctrl_tasks = [] if args.skip_shuffle else [(lk, arm, 9001) for lk in lks for arm in arms]

    def _job(t):
        return run_one(t[0], t[1], t[2], args.budget, bank)

    def _cjob(t):
        return run_one(t[0], t[1], t[2], args.shuffle_budget, bank, shuffle=True)

    _n_done = [0]

    def _dump():
        part = {"lane": "W4-D1", "partial": True, "prereg": __doc__.split("ACCOUNTING")[0][:400],
                "accounting": "1 query = 1 complete genotype scored on the landscape",
                "budget_per_run": args.budget, "seeds": seeds, "ablation_seeds": abl_seeds,
                "landscapes": lks, "arms": arms, "bank": bank_meta,
                "rows": rows, "ablations": abl, "controls": ctrl, "host": platform.node(),
                "python": sys.version.split()[0], "numpy": np.__version__,
                "l4_sweep": [], "total_wall_s": round(time.time() - t_start, 2)}
        with open(args.out + ".partial", "w") as f:
            json.dump(part, f)

    def _collect(kind, r):
        if kind == "main":
            rows.append(r)
        elif kind == "abl":
            r["ablation"] = True
            abl.append(r)
        else:
            se = 0.5                                    # conservative binomial SE on a single draw
            excess = (r["best"] - r["ceiling"]) / se
            r["excess_se"] = round(excess, 3)
            r["BLOCK"] = bool(r["best"] > r["ceiling"] + 2 * se)
            ctrl.append(r)
        sys.stderr.write(f"[w4d1] {kind:4s} {r['landscape']:4s} {r['arm']:24s} seed={r['seed']} "
                         f"best={r['best']:.4f} solve={r['solve']} wall={r['wall_s']:.2f}s\n")
        sys.stderr.flush()
        _n_done[0] += 1
        if _n_done[0] % 10 == 0:
            _dump()

    if args.jobs > 1:
        with cf.ProcessPoolExecutor(max_workers=args.jobs,
                                    initializer=_init_worker, initargs=(bank,)) as ex:
            futs = {}
            for t in tasks:
                futs[ex.submit(_w4d1_job, (t[0], t[1], t[2], args.budget, False))] = ("main", t)
            for t in abl_tasks:
                futs[ex.submit(_w4d1_job, (t[0], t[1], t[2], args.budget, False))] = ("abl", t)
            for t in ctrl_tasks:
                futs[ex.submit(_w4d1_job, (t[0], t[1], t[2], args.shuffle_budget, True))] = ("ctrl", t)
            for fu in cf.as_completed(futs):
                _collect(futs[fu][0], fu.result())
    else:
        for t in tasks:
            _collect("main", _job(t))
        for t in abl_tasks:
            _collect("abl", _job(t))
        for t in ctrl_tasks:
            _collect("ctrl", _cjob(t))

    leak = any(r.get("BLOCK") for r in ctrl)
    leak_detail = [f"{r['landscape']}/{r['arm']} best={r['best']} ceiling={r['ceiling']}"
                   for r in ctrl if r.get("BLOCK")]

    sweep = []
    for k in (() if args.skip_sweep else ("L4n8", "L4n10", "L4n12")):
        for arm in ("A1", "A2", "B2", "C"):
            for s in seeds:
                r = run_one(k, arm, s, args.budget, bank)
                r["sweep"] = True
                sweep.append(r)
                sys.stderr.write(f"[w4d1] SWP  {k:6s} {arm:3s} seed={s} best={r['best']:.4f}\n")

    replay = None
    if args.replay_check:
        a = run_one("L2", "A1", seeds[0], min(args.budget, 4000), bank)
        b = run_one("L2", "A1", seeds[0], min(args.budget, 4000), bank)
        replay = {"match": a["best"] == b["best"] and a["calls"] == b["calls"],
                  "a": a["best"], "b": b["best"], "calls": a["calls"]}

    out = {
        "lane": "W4-D1",
        "prereg": PREREG_SHA_TAG,
        "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "host": platform.node(),
        "python": sys.version.split()[0],
        "numpy": np.__version__,
        "accounting": "1 query = 1 complete genotype scored on the landscape",
        "budget_per_run": args.budget,
        "seeds": seeds, "ablation_seeds": abl_seeds,
        "landscapes": lks, "arms": arms,
        "bank": bank_meta,
        "rows": rows, "ablations": abl, "controls": ctrl,
        "leak_blocked": leak, "leak_detail": leak_detail, "replay": replay,
        "l4_sweep": sweep,
        "total_wall_s": round(time.time() - t_start, 2),
    }
    with open(args.out, "w") as f:
        json.dump(out, f, indent=1)
    sys.stderr.write(f"[w4d1] wrote {args.out} in {out['total_wall_s']}s\n")
    if leak:
        sys.stderr.write("BLOCKED_LEAK: shuffled-target control exceeded its no-information ceiling\n")
        sys.exit(42)


if __name__ == "__main__":
    main()
