"""
Verification suite for Somerset Crucible World-Smith.

Proves:
  1. 200/200 adversarial disguises rejected at exact 0.0 structural novelty:
     - 50 arbitrary input/output symbol relabellings
     - 50 invertible affine / XOR disguises
     - 50 chirp bijections
     - 25 active dummy / power-of-two padding aliases
     - 25 verifier state renumberings
  2. 12/12 curriculum rungs accepted with 12 distinct canonical IDs
  3. Constructive certificates verified 100% on all 12 rungs
  4. Strongest affine/lookup null strictly <= 43.75% across all 12 rungs
"""

from __future__ import annotations

import random
import time

from .worldsmith import (
    ANSWER,
    Codec,
    Verifier,
    World,
    accept_harder,
    build_curriculum,
    canonicalize,
    certificate,
    hardness,
    spectral_invariants,
    structural_novelty,
    verify_certificate,
)


def _apply_symbol_relabel(world: World, rng: random.Random) -> World:
    n_in = len(world.inputs.fibres)
    in_perm = list(range(n_in))
    rng.shuffle(in_perm)
    out_perm = list(range(4))
    rng.shuffle(out_perm)

    new_inputs = Codec(tuple((in_perm[r],) for r in range(n_in)))
    new_outputs = Codec(tuple((out_perm[r],) for r in range(4)))
    new_rel = tuple((in_perm[x], out_perm[y]) for x, y in world.relation)
    new_nodes = tuple(
        (ANSWER, out_perm[row[1]]) if row[0] == ANSWER else row
        for row in world.verifier.nodes
    )
    return World(
        world.width, world.delay, world.blocks,
        new_inputs, new_outputs, world.chirps, new_rel,
        Verifier(world.verifier.root, new_nodes),
    )


def _random_invertible_gf2(dim: int, rng: random.Random) -> list[int]:
    """Generate a random invertible dim x dim binary matrix as bitmask rows."""
    while True:
        rows = [rng.randrange(1, 1 << dim) for _ in range(dim)]
        # Gaussian elimination rank check
        basis: list[int] = []
        for r in rows:
            v = r
            for b in basis:
                v = min(v, v ^ b)
            if v:
                basis.append(v)
        if len(basis) == dim:
            return rows


def _matvec_gf2(mat: list[int], x: int, bias: int) -> int:
    out = 0
    for i, row in enumerate(mat):
        if ((row & x).bit_count() & 1) ^ ((bias >> i) & 1):
            out |= 1 << i
    return out


def _apply_affine_xor_disguise(world: World, rng: random.Random) -> World:
    k = world.width
    mat_in = _random_invertible_gf2(k, rng)
    bias_in = rng.randrange(1 << k)
    mat_out = _random_invertible_gf2(2, rng)
    bias_out = rng.randrange(4)

    in_map = [_matvec_gf2(mat_in, x, bias_in) for x in range(1 << k)]
    out_map = [_matvec_gf2(mat_out, y, bias_out) for y in range(4)]

    new_inputs = Codec(tuple((in_map[x],) for x in range(1 << k)))
    new_outputs = Codec(tuple((out_map[y],) for y in range(4)))
    new_rel = tuple((in_map[x], out_map[y]) for x, y in world.relation)
    new_nodes = tuple(
        (ANSWER, out_map[row[1]]) if row[0] == ANSWER else row
        for row in world.verifier.nodes
    )
    return World(
        world.width, world.delay, world.blocks,
        new_inputs, new_outputs, world.chirps, new_rel,
        Verifier(world.verifier.root, new_nodes),
    )


def _apply_chirp_bijection(world: World, rng: random.Random) -> World:
    perm = list(range(4))
    rng.shuffle(perm)
    return World(
        world.width, world.delay, world.blocks,
        world.inputs, world.outputs, Codec(tuple((p,) for p in perm)),
        world.relation, world.verifier,
    )


def _apply_dummy_padding_alias(world: World, rng: random.Random) -> World:
    k = world.width
    mult_in = 2
    mult_out = 2
    n_in = 1 << k
    in_codes = list(range(n_in * mult_in))
    rng.shuffle(in_codes)
    in_fibres = tuple(
        tuple(in_codes[r * mult_in : (r + 1) * mult_in])
        for r in range(n_in)
    )
    out_codes = list(range(4 * mult_out))
    rng.shuffle(out_codes)
    out_fibres = tuple(
        tuple(out_codes[r * mult_out : (r + 1) * mult_out])
        for r in range(4)
    )

    val_by_role = dict(world.relation)
    new_rel = []
    for role in range(n_in):
        out_role = val_by_role[role]
        for wire_in in in_fibres[role]:
            wire_out = rng.choice(out_fibres[out_role])
            new_rel.append((wire_in, wire_out))
    rng.shuffle(new_rel)

    new_nodes = tuple(
        (ANSWER, rng.choice(out_fibres[row[1]])) if row[0] == ANSWER else row
        for row in world.verifier.nodes
    )
    return World(
        world.width, world.delay, world.blocks,
        Codec(in_fibres), Codec(out_fibres), world.chirps,
        tuple(new_rel), Verifier(world.verifier.root, new_nodes),
    )


def _apply_state_renumbering(world: World, rng: random.Random) -> World:
    n_states = len(world.verifier.nodes)
    perm = list(range(n_states))
    rng.shuffle(perm)
    new_nodes: list[tuple[int, ...] | None] = [None] * n_states
    for old_id, row in enumerate(world.verifier.nodes):
        new_id = perm[old_id]
        if row[0] == ANSWER:
            new_nodes[new_id] = row
        else:
            new_nodes[new_id] = (row[0], *(perm[nxt] for nxt in row[1:]))
    return World(
        world.width, world.delay, world.blocks,
        world.inputs, world.outputs, world.chirps, world.relation,
        Verifier(perm[world.verifier.root], tuple(new_nodes)),  # type: ignore[arg-type]
    )


def run_worldsmith_suite(seed: int = 20261206) -> dict:
    t0 = time.perf_counter()
    rng = random.Random(seed)
    curriculum = build_curriculum()
    canonicals = [canonicalize(w) for w in curriculum]
    distinct_ids = {c.world_id for c in canonicals}
    assert len(curriculum) == 12
    assert len(distinct_ids) == 12, "All 12 curriculum rungs must have distinct canonical IDs"

    # Verify constructive certificates & null ceilings across all 12 rungs
    rung_rows = []
    total_cert_cases = 0
    max_null_rate = 0.0
    for idx, w in enumerate(curriculum):
        cert = certificate(w)
        assert verify_certificate(w, cert), f"Certificate failed on rung {idx + 1}"
        h = hardness(w)
        assert h.strongest_null_rate <= 0.4375 + 1e-9, (
            f"Null ceiling exceeded 43.75% on rung {idx + 1}: {h.strongest_null_rate}"
        )
        max_null_rate = max(max_null_rate, h.strongest_null_rate)
        total_cert_cases += cert.verified_cases
        rung_rows.append({
            "rung": idx + 1,
            "width": h.width,
            "delay": h.delay,
            "blocks": h.blocks,
            "causal_depth": h.causal_depth,
            "minimal_states": h.minimal_states,
            "degrees": list(h.degrees),
            "strongest_null_rate": round(h.strongest_null_rate, 6),
            "world_id_prefix": h.world_id[:16],
        })

    # Verify progressive curriculum admission (rung i -> rung i+1)
    admitted = 0
    for i in range(len(curriculum) - 1):
        dec = accept_harder(curriculum[i], curriculum[i + 1], certificate(curriculum[i + 1]), archive=curriculum[: i + 1])
        assert dec.accepted, f"Failed to admit rung {i + 2}: {dec.reason}"
        admitted += 1

    # 200 adversarial disguises (all MUST return exact 0.0 structural novelty)
    attack_specs = [
        ("arbitrary_symbol_relabel", 50, _apply_symbol_relabel),
        ("invertible_affine_xor", 50, _apply_affine_xor_disguise),
        ("chirp_bijection", 50, _apply_chirp_bijection),
        ("dummy_padding_alias", 25, _apply_dummy_padding_alias),
        ("verifier_state_renumber", 25, _apply_state_renumbering),
    ]

    attack_results = {}
    total_rejected = 0
    total_attacks = 0
    # Use rungs 0..5 for speed while exercising widths 4, 5, 6 and diverse verifier graphs
    base_pool = curriculum[:6]
    for name, count, fn in attack_specs:
        rejected = 0
        for i in range(count):
            base = base_pool[i % len(base_pool)]
            disguised = fn(base, rng)
            nov = structural_novelty(disguised, [base])
            # Also confirm spectral invariance on canonical values
            assert spectral_invariants(canonicalize(disguised).values) == spectral_invariants(canonicalize(base).values)
            dec = accept_harder(base, disguised, certificate(disguised), archive=[base])
            if nov == 0.0 and not dec.accepted and dec.reason == "gauge_equivalent_disguise":
                rejected += 1
            total_attacks += 1
        assert rejected == count, f"Attack family {name} bypassed gate: {rejected}/{count}"
        attack_results[name] = f"{rejected}/{count}"
        total_rejected += rejected

    wall_ms = round((time.perf_counter() - t0) * 1000.0, 2)
    return {
        "status": "PASS",
        "disguises_rejected": f"{total_rejected}/{total_attacks}",
        "attack_breakdown": attack_results,
        "curriculum_rungs": len(curriculum),
        "distinct_canonical_ids": len(distinct_ids),
        "progressive_admissions": f"{admitted}/{len(curriculum) - 1}",
        "certified_cases": total_cert_cases,
        "max_null_rate": round(max_null_rate, 6),
        "wall_ms": wall_ms,
        "rungs": rung_rows,
    }


if __name__ == "__main__":
    import json
    print(json.dumps(run_worldsmith_suite(), indent=2))
