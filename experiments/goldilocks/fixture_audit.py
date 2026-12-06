"""Independently decode retained fixtures and verify true-target provenance."""
from pathlib import Path
import struct


def next_state(s):
    return (s >> 1) | (((s ^ (s >> 2) ^ ((s >> 4) & (s >> 5))) & 1) << 7)


def states(allele):
    for _ in range(32):
        yield allele
        allele = next_state(allele)


def chip(family, allele, j, state):
    if family == "protocol":
        a, b, c = state & 1, (state >> 1) & 1, (state >> 5) & 1
    else:
        i, half = j & 7, j >> 3
        a = (allele >> i) & 1
        b = (allele >> ((i + 1 + half) & 7)) & 1
        c = (allele >> ((i + 3 + half) & 7)) & 1
    return a | (b << 1) | ((c ^ (a & b)) << 2)


def words(family, allele):
    planes = [0, 0, 0]
    for j, st in enumerate(states(allele)):
        symbol = chip(family, allele, j, st)
        for bit in range(3):
            planes[bit] |= ((symbol >> bit) & 1) << j
    return tuple(planes)


TABLES = {f: {words(f, a): a for a in range(256)} for f in ("tree", "protocol")}


def field_product(a, b):
    product = 0
    for bit in range(3):
        if b & (1 << bit):
            product ^= a
        a <<= 1
        if a & 8:
            a ^= 11
    return product


def inspect_true(path, family):
    data = Path(path).read_bytes()
    if (data[:4] != b"GLW6" or data[4] != (family == "protocol")
            or data[5] != 0 or len(data) != 22 + 48 * 12 + 4096 + 512):
        raise RuntimeError(f"invalid true fixture {path}")
    table = TABLES[family]
    if len(table) != 256:
        raise RuntimeError("noninjective scoring signatures")
    target, dec = [
        tuple(table[struct.unpack_from("<III", data, 22 + 12 * (base + i))] for i in range(16))
        for base in (0, 16)
    ]
    overlaps = 0
    if family == "protocol":
        audit_base = 22 + 48 * 12
        for locus in range(16):
            used = set(states(target[locus])) | set(states(dec[locus]))
            for j, st in enumerate(states(target[locus])):
                stratum = j * 16 + locus
                audit_state = st ^ data[audit_base + 4096 + stratum]
                overlaps += audit_state in used
                used.add(audit_state)
                symbol = chip(family, target[locus], j, audit_state)
                x, y = (j * 5 + 1) & 7, ((j >> 2) + j * 3) & 7
                expected = bytes(symbol ^ field_product(x, y) ^ t for t in range(8))
                start = audit_base + stratum * 8
                if expected != data[start:start + 8]:
                    raise RuntimeError(f"audit palette disagrees with audited state: {path}")
        if overlaps:
            raise RuntimeError(f"{overlaps} audit/scoring overlaps or duplicate states: {path}")
    return target, overlaps
