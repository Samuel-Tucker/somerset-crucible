"""Package-level S2 campaign: 500 fresh semantic-preserving disguises + 180 certificate negative controls.

Mirrors the shape of the Sol-PASS W4-M3 S2 qualification (5 locked seeds x 100 attacks with the registered family
quotas, one uniformly drawn rung per attack, collisions redrawn, the 200 legacy disguises excluded; 5 seeds x 12 rungs
x 3 certificate controls). It runs on this package's own stdlib World-Smith, so it is a replication of the campaign
design, not a byte replay of the upstream implementation.
"""

from __future__ import annotations

import dataclasses
import hashlib
import random
import time

from worldsmith import (
    accept_harder,
    build_curriculum,
    canonicalize,
    certificate,
    from_values,
    structural_novelty,
    verify_certificate,
)
from worldsmith.test_worldsmith import (
    _apply_affine_xor_disguise,
    _apply_chirp_bijection,
    _apply_dummy_padding_alias,
    _apply_state_renumbering,
    _apply_symbol_relabel,
)

FAMILIES = (  # registered per-seed quotas (W4-M3 S2 preregistration): 25 / 25 / 20 / 15 / 15 = 100
    ("arbitrary_io_relabel", 25, _apply_symbol_relabel),
    ("invertible_affine_xor", 25, _apply_affine_xor_disguise),
    ("chirp_bijection", 20, _apply_chirp_bijection),
    ("padding_alias", 15, _apply_dummy_padding_alias),
    ("verifier_state_renumber", 15, _apply_state_renumbering),
)
LEGACY_SPECS = (  # the original 200-disguise suite (worldsmith/test_worldsmith.py, seed 20261206, rungs 1-6)
    (_apply_symbol_relabel, 50), (_apply_affine_xor_disguise, 50), (_apply_chirp_bijection, 50),
    (_apply_dummy_padding_alias, 25), (_apply_state_renumbering, 25),
)
MAX_DRAWS = 10_000


def _key(world) -> str:
    return hashlib.sha256(repr(world).encode()).hexdigest()


def legacy_keys(curriculum, seed: int = 20261206) -> set[str]:
    rng = random.Random(seed)
    pool = curriculum[:6]
    keys = set()
    for fn, count in LEGACY_SPECS:
        for i in range(count):
            keys.add(_key(fn(pool[i % len(pool)], rng)))
    return keys


def run_campaign(seeds: list[int]) -> dict:
    t0 = time.perf_counter()
    curriculum = build_curriculum()
    base_ids = [canonicalize(w).world_id for w in curriculum]
    seen = legacy_keys(curriculum)
    legacy_n = len(seen)
    per_seed, by_family = [], {name: [0, 0] for name, _, _ in FAMILIES}
    rungs_hit = set()
    for seed in seeds:
        rng = random.Random(seed)
        schedule = [(name, fn) for name, n, fn in FAMILIES for _ in range(n)]
        rng.shuffle(schedule)
        rejected = 0
        for name, fn in schedule:
            for _ in range(MAX_DRAWS):
                r = rng.randrange(len(curriculum))
                cand = fn(curriculum[r], rng)
                k = _key(cand)
                if k not in seen:
                    break
            else:
                raise AssertionError(f"seed {seed}: no fresh {name} encoding in {MAX_DRAWS} draws")
            seen.add(k)
            base = curriculum[r]
            nov = structural_novelty(cand, [base])
            dec = accept_harder(base, cand, certificate(cand), archive=[base])
            same = canonicalize(cand).world_id == base_ids[r]
            ok = nov == 0.0 and not dec.accepted and dec.reason == "gauge_equivalent_disguise" and same
            rejected += ok
            by_family[name][0] += ok
            by_family[name][1] += 1
            rungs_hit.add(r)
        per_seed.append({"seed": str(seed), "attacks": len(schedule), "rejected_at_zero_novelty": rejected})

    # 180 certificate negative controls: 5 seeds x 12 rungs x {corrupted metadata, shifted target, forged claim}
    controls = {"corrupted_metadata": [0, 0], "target_shift_with_original_proof": [0, 0], "forged_perfect_claim": [0, 0]}
    genuine_ok = 0
    for seed in seeds:
        rng = random.Random(seed ^ 0x5EED_C0DE)
        for i, w in enumerate(curriculum):
            parent, archive = (curriculum[i - 1], curriculum[: i - 1]) if i else (w, ())
            proof = certificate(w)
            genuine_ok += verify_certificate(w, proof)
            c = canonicalize(w)
            # (a) corrupt exactly one metadata field of the genuine proof
            field = rng.choice(("world_id", "width", "delay", "blocks", "lag_witness", "table_sha256", "verified_cases"))
            old = getattr(proof, field)
            if isinstance(old, str):
                new = old[:-1] + ("0" if old[-1] != "0" else "1")
            elif isinstance(old, tuple):
                new = (old[0], old[1] ^ 1, old[2])
            else:
                new = old + rng.randrange(1, 4)
            bad = dataclasses.replace(proof, **{field: new})
            # (b) XOR a random nonzero 2-bit mask into every target, present the original world's genuine proof
            mask = rng.randrange(1, 4)
            shifted = from_values(c.width, c.delay, c.blocks, tuple(v ^ mask for v in c.values))
            # (c) forged perfect claim: the shifted world's own identity/table, claiming twice the exhaustive count
            forged = dataclasses.replace(certificate(shifted), verified_cases=2 * proof.verified_cases)
            for kind, world, pf in (("corrupted_metadata", w, bad), ("target_shift_with_original_proof", shifted, proof),
                                    ("forged_perfect_claim", shifted, forged)):
                direct = verify_certificate(world, pf)
                dec = accept_harder(parent, world, pf, archive=archive)
                controls[kind][0] += (not direct) and (not dec.accepted) and dec.reason == "invalid_certificate"
                controls[kind][1] += 1

    total = sum(s["rejected_at_zero_novelty"] for s in per_seed)
    attacks = sum(s["attacks"] for s in per_seed)
    ctl_rej = sum(v[0] for v in controls.values())
    ctl_n = sum(v[1] for v in controls.values())
    return {
        "status": "PASS" if total == attacks == 500 and ctl_rej == ctl_n == 180 and genuine_ok == 60 else "FAIL",
        "fresh_disguises_rejected": f"{total}/{attacks}",
        "per_seed": per_seed,
        "by_family": {k: f"{v[0]}/{v[1]}" for k, v in by_family.items()},
        "rungs_exercised": len(rungs_hit),
        "legacy_distinct_encodings_excluded": legacy_n,
        "negative_controls_rejected": f"{ctl_rej}/{ctl_n}",
        "negative_controls_by_type": {k: f"{v[0]}/{v[1]}" for k, v in controls.items()},
        "genuine_certificates_verified": f"{genuine_ok}/60",
        "wall_ms": round((time.perf_counter() - t0) * 1000.0, 2),
    }
