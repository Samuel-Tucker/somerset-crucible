#!/usr/bin/env python3
"""Verify byte-complete snapshots, the reference's canonical FNV ordering and observed energy."""
from array import array
import gzip
import hashlib
import json
from pathlib import Path
import subprocess
import sys

def verify(expected,out):
    checks=json.loads((expected/'oracle.json').read_text())['cases']
    if not checks or len({c['name'] for c in checks})!=len(checks):
        raise ValueError('empty or duplicate oracle cases')
    if {p.name for p in out.glob('*.u32')}!={c['name']+'.u32' for c in checks}:
        raise ValueError('missing or unexpected snapshots')
    rows=[]
    for c in checks:
        name=c['name']; path=out/(name+'.u32')
        with gzip.open(expected/(name+'.u32.gz'),'rb') as f: gold=f.read()
        actual=path.read_bytes()
        if len(gold)!=4*c['state_words'] or not gold or len(actual)!=len(gold):
            raise ValueError(f'{name}: incomplete state')
        if hashlib.sha256(gold).hexdigest()!=c['sha256']:
            raise ValueError(f'{name}: oracle SHA-256 mismatch')
        diffs=0
        if actual!=gold:
            a,b=array('I'),array('I');a.frombytes(actual);b.frombytes(gold)
            diffs=sum(x!=y for x,y in zip(a,b))
        digest,energy,mid_drift=subprocess.check_output(['./state_digest',expected/(name+'.input'),path,str(c['generations'])],text=True).split()
        rows.append({'name':name,'state_words':len(actual)//4,'state_diffs':diffs,'reference_fnv1a64':c['reference_fnv1a64'],
                     'actual_fnv1a64':digest,'energy':int(energy),'end_energy_drift':abs(int(energy)-c['initial_energy']),
                     'peak_phase_ledger_drift':int(mid_drift)})
    result={'cases':rows,'state_words':sum(r['state_words'] for r in rows),
            'state_diffs':sum(r['state_diffs'] for r in rows),
            'max_energy_drift':max(max(r['end_energy_drift'],r['peak_phase_ledger_drift']) for r in rows),
            'all_digests_match':all(r['actual_fnv1a64']==r['reference_fnv1a64'] for r in rows)}
    result['pass']=result['state_diffs']==0 and result['max_energy_drift']==0 and result['all_digests_match']
    (out/'parity.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k!='cases'}))
    return result['pass']

if __name__=='__main__':
    raise SystemExit(0 if verify(Path('expected'),Path(sys.argv[1])) else 1)

