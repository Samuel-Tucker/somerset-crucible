"""Check the linked profile archive, not only the pre-link codelet object."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
from audit_binary import symbols

helpers = re.compile(r"(?:__|__aeabi_|__gnu_)(?:[us]?(?:div|mod|rem)|[ui]+div)", re.I)
opcodes = re.compile(r"^(?:(?:[usif]?(?:div|rem|mod)(?:mod)?)(?:\.[a-z0-9]+)?|__.*(?:div|mod|rem).*)$", re.I)

def members(path):
    with path.open("rb") as archive:
        if archive.read(8) != b"!<arch>\n":
            raise ValueError("invalid ar archive")
        while header := archive.read(60):
            if len(header) != 60 or header[-2:] != b"`\n":
                raise ValueError("invalid ar member header")
            size = int(header[48:58])
            name = header[:16].decode("ascii").strip().removesuffix("/")
            data = archive.read(size)
            if len(data) != size:
                raise ValueError("truncated ar member")
            yield name, data
            if size & 1:
                archive.read(1)

def main():
    parser = argparse.ArgumentParser()
    for name in ("gp", "exe", "archive", "assembly", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    tiles, matches = set(), {}
    obj = subprocess.check_output(["pop-objdump","extract","ipu1",args.gp])
    codelet_symbols = symbols(obj)
    helper_names = sorted(s for s in codelet_symbols if helpers.search(s))
    for name, blob in members(args.archive):
        part = re.fullmatch(r"t_(\d+)\.elf",name)
        if not part:
            continue
        tile = int(part[1])
        if tile in tiles:
            raise ValueError(f"duplicate tile {tile}")
        tiles.add(tile)
        hits = sorted(s for s in symbols(blob) if helpers.search(s))
        if hits:
            matches[name] = hits
    if tiles != set(range(2432)):
        raise ValueError("incomplete tile ELF set")
    lines = args.assembly.read_text().splitlines()
    asm_hits = []
    for line in lines:
        instruction = line.partition("//")[0].strip()
        if instruction and (helpers.search(instruction) or any(opcodes.fullmatch(tok) for tok in instruction.split())):
            asm_hits.append(instruction)
    sha = lambda path: hashlib.file_digest(path.open("rb"),"sha256").hexdigest()
    result = {"tile_elf_count": len(tiles), "codelet_symbol_count": len(codelet_symbols),
              "DIV_SYMS": len(set(helper_names).union(*(set(v) for v in matches.values()))),
              "codelet_matches":helper_names,"linked_tile_matches":matches,
              "assembly_source":"popc -O3 -target ipu1 -S", "assembly_matches":asm_hits,
              "sha256":{str(path):sha(path) for path in (args.gp,args.exe,args.archive,args.assembly)}}
    args.output.write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps({k:result[k] for k in ("tile_elf_count","DIV_SYMS","assembly_matches")}))
    return bool(result["DIV_SYMS"] or asm_hits)

if __name__=="__main__":
    raise SystemExit(main())

