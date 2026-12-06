import json,re,subprocess,sys,hashlib
from pathlib import Path
from audit_linked import members
from audit_binary import symbols
root=Path(sys.argv[1])
# Positive inventory for user code: every assembly instruction must be a known integer,
# load/store, branch, or Poplar worker-management instruction. Unknown mnemonics fail.
integer=set("add sub and andc or orc xor xnor not neg mul mov movnz movz setzi setzi16 cmpeq cmpne cmpult cmpslt cmpule cmpsle shl shr shrs rotl clz popcnt ld32 ld32step ldz8 ldz16 st32 stm32 st32step sort4x16lo ld64 st64 lds16 lds8 get getid br brz brnz brnzdec bri call exitz exit nop sync run gettileid".split())
asm=(root/'kernel.s').read_text()
ops=sorted(set(re.findall(r'^\s+([a-z][\w.]+)(?:\s|$)',asm,re.M)))
helpers=re.compile(r'^__(?:aeabi_|gnu_|(?:add|sub|mul|neg|div|mod|rem|cmp|eq|ne|lt|le|gt|ge|unord|extend|trunc|float|fix|ashl|ashr|lshr|udiv|umod|clz|ctz|popcount|parity|bswap)(?:.*(?:sf|df|tf|di|ti)|[sud]i)[a-z0-9]*|stack_chk_fail|builtin_trap|cxa_throw|trap)$',re.I)
obj=subprocess.check_output(['pop-objdump','extract','ipu1',root/'kernel.gp'])
model_ipu=subprocess.check_output(["pop-objdump","extract","ipu1",root/"functional.gp"])
assert obj==model_ipu, "IPU object differs between production and CPU-model packages"
elf_names=set(symbols(obj))
tile_syms=set();tile_ids=set()
for n,b in members(root/'pva/archive.a'):
 m=re.fullmatch(r't_(\d+)\.elf',n)
 if m:
    assert int(m[1]) not in tile_ids
    tile_ids.add(int(m[1]));tile_syms.update(symbols(b))
assert tile_ids==set(range(2432))
helper_hits=sorted(s for s in tile_syms|elf_names if helpers.search(s))
calls=sorted(set(re.findall(r'^\s*call\s+\$\w+,\s*(\S+)',asm,re.M)))
bad_calls=[c for c in calls if c not in {'__st8','__ld8'} and not re.match(r'^(?:_ZN2s5|_ZN[0-9]+(?:Prepare|Pack|Receive|Gate|Epoch))',c)]
result={'same_ipu_object_in_both_packages':True,'ipu_object_sha256':hashlib.sha256(obj).hexdigest(),'tile_elfs':len(tile_ids),'unknown_user_opcodes':sorted(set(ops)-integer),'assembly_opcode_inventory':ops,'user_call_targets':calls,'unrecognised_call_targets':bad_calls,'linked_support_helper_matches':helper_hits,'codelet_elf_symbols':sorted(elf_names),'linked_unique_symbol_count':len(tile_syms),'stack_guards':asm.count(', _stackoverflow'),'note':'SDK stack guard branches are compiler-inserted. Audit covers user compiler assembly and codelet/linked ELF symbol names, not instruction disassembly of Poplar runtime.'}
(root/'integer-audit.json').write_text(json.dumps(result,indent=2)+'\n')
if result['unknown_user_opcodes'] or helper_hits or bad_calls:raise SystemExit(1)

