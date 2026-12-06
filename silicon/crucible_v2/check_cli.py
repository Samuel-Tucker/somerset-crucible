import json,re
from pathlib import Path
cases={c['name']:c for c in json.loads(Path('expected/oracle.json').read_text())['cases']}
rows=[]
for name,path in [('canonical_1','one-ref.log'),('canonical_20','canonical-ref.log'),('muted_8','muted-ref.log')]:
    c=cases[name]
    matches=re.findall(r'^gen (\d+) digest 0x([0-9a-f]+) alive (\d+) stage_exact ([0-9.]+) ledger (\d+) drift (\d+)$',Path(path).read_text(),re.M)
    gen,digest,alive,exact,energy,drift=matches[-1]
    if (int(gen),digest,int(energy),int(drift))!=(c['generations'],c['reference_fnv1a64'],c['initial_energy'],0):
        raise ValueError('frozen CLI disagreed with archived CPU oracle on '+name)
    rows.append({'case':name,'fnv1a64':digest,'ledger':int(energy),'generations':int(gen),'drift':0})
Path('cpu-cli-parity.json').write_text(json.dumps(rows,indent=2)+'\n')

gold=[]
for line in Path('frozen/golden_digests.txt').read_text().splitlines():
    m=re.match(r'^(meme2 )?gen (\d+) digest 0x([0-9a-f]+).* ledger (\d+) drift (\d+)$',line)
    if not m: continue
    mode,n,digest,energy,drift=m.groups()
    name=('meme2_'+n) if mode else ('canonical_1' if n=='1' else 'default_'+n)
    c=cases[name]
    if c['reference_fnv1a64']!=digest or c['initial_energy']!=int(energy) or int(drift): raise ValueError('frozen vector disagrees: '+name)
    gold.append({'case':name,'fnv1a64':digest,'ledger':int(energy)})
assert len(gold)==8
Path('golden-checkpoints.json').write_text(json.dumps(gold,indent=2)+'\n')
