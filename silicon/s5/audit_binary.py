#!/usr/bin/env python3
"""Extract real IPU1 ELF and inspect actual symbol tables. Never infer DIV_SYMS from source."""
import argparse, hashlib, json, pathlib, re, struct, subprocess


def symbols(data):
    if data[:4] != b'\x7fELF':
        raise ValueError('pop-objdump did not produce ELF')
    end = '<' if data[5] == 1 else '>'
    if data[4] == 1:
        shoff = struct.unpack_from(end+'I', data, 32)[0]
        size, count = struct.unpack_from(end+'HH', data, 46)
        fmt = end+'IIIIIIIIII'
    elif data[4] == 2:
        shoff = struct.unpack_from(end+'Q', data, 40)[0]
        size, count = struct.unpack_from(end+'HH', data, 58)
        fmt = end+'IIQQQQIIQQ'
    else:
        raise ValueError('unsupported ELF class')
    sections = [struct.unpack_from(fmt, data, shoff+i*size) for i in range(count)]
    out = set()
    for sec in sections:
        if sec[1] not in (2, 11):
            continue
        strings = sections[sec[6]]
        names = data[strings[4]:strings[4]+strings[5]]
        if sec[9] == 0:
            raise ValueError('zero symbol entry size')
        for off in range(sec[4], sec[4]+sec[5], sec[9]):
            idx = struct.unpack_from(end+'I', data, off)[0]
            name = names[idx:].split(b'\0', 1)[0].decode('utf8', 'replace')
            if name:
                out.add(name)
    if not out:
        raise ValueError('no symbols found; cannot prove division gate')
    return sorted(out)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('gp'); p.add_argument('output')
    a = p.parse_args()
    gp = pathlib.Path(a.gp)
    result = subprocess.run(['pop-objdump', 'extract', 'ipu1', str(gp)], check=True, stdout=subprocess.PIPE)
    syms = symbols(result.stdout)
    matches = [s for s in syms if re.search(r'(__|__aeabi_)(u?div|u?mod|divmod|uidiv|idiv)', s, re.I)]
    evidence = {'schema': 1, 'artifact': str(gp), 'sha256': hashlib.sha256(gp.read_bytes()).hexdigest(),
                'elf_sha256': hashlib.sha256(result.stdout).hexdigest(),
                'method': 'pop-objdump extract ipu1; ELF SYMTAB/DYNSYM inspection',
                'symbol_count': len(syms), 'DIV_SYMS': len(matches), 'division_symbols': matches,
                'pass': not matches, 'scope': 'linked codelet ELF symbols; no cycle bound implied'}
    pathlib.Path(a.output).write_text(json.dumps(evidence, indent=2)+'\n')
    print(json.dumps(evidence))
    return bool(matches)

if __name__ == '__main__':
    raise SystemExit(main())
