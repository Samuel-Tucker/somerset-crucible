"""W5-C2 scorer: recompute all registered gate statistics from raw train_/obs_ traces and baselines_w5.json.
Usage: python3 score.py [first_seed last_seed]   (defaults: the 12 registered seeds)"""
import json, math, sys, statistics as st
from collections import Counter, defaultdict
from pathlib import Path
T975={4:2.776445105,11:2.20098516}
def need(ok,msg="receipt incomplete/inconsistent"):
    if not ok: raise ValueError(msg)
lo,hi=(int(sys.argv[1]),int(sys.argv[2])) if len(sys.argv)==3 else (62501,62512)
seeds=list(range(lo,hi+1))
def ci(xs):
    need(len(xs)==len(seeds))
    mu=st.mean(xs); d=T975[len(xs)-1]*st.stdev(xs)/math.sqrt(len(xs))
    return dict(mean=mu,lower95=mu-d,upper95=mu+d)
arms=['full','static','neutral']
rows=[]
for seed in seeds:
    rows.append(r:={'seed':seed})
    occ=defaultdict(Counter); cens=Counter(); traces=[]; final=None; unlock=None
    lines=Path(f'train_{seed}.txt').read_text().splitlines()
    r['clause_order']=list(map(int,lines[0].split()[4:]))
    for line in lines:
        s=line.split()
        if s[0]=='A':
            g,a,j=map(int,s[1:4]); w=int(g>75000)
            occ[w,a][(j,s[4])]+=int(s[5]);cens[g,a]+=int(s[5])
        elif s[0]=='T':
            g,F,D=map(int,s[1:4])
            ts=[list(map(int,s[14+4*a:18+4*a])) for a in range(3)]
            wrong=list(map(float,s[26:29]))
            need(ts[0][0]==ts[2][0] and all(x[1]==g for x in ts))
            traces.append(dict(gen=g,unlocked=F,depth_cap=D,births=[x[0] for x in ts],wrong_bits=wrong,
                               depth_hist=[int(s[6+2*d]) for d in range(4)]))
            if g==100000: final=ts
        elif s[0]=='U':
            unlock=dict(clause=list(map(int,s[2:9])),depth=list(map(int,s[10:13])))
    need([t['gen'] for t in traces]==list(range(0,100001,1000)) and final and unlock)
    need(all(cens[g,a]==256 for g in range(51000,100001,1000) for a in (0,2)))
    r['ledger']={a:dict(zip(('births','checks','max_drift','ATP_transferred'),v)) for a,v in zip(arms,final)}
    r['curriculum']=dict(unlock_generation_clauses_2_to_8=unlock['clause'],unlock_generation_depth_2_to_4=unlock['depth'],
        final_depth_histogram_1_to_4=traces[-1]['depth_hist'],
        wrong_bits_full_at={str(t['gen']):t['wrong_bits'][0] for t in traces if t['gen'] in (0,1000,10000,50000,100000)})
    r['activity']=[]
    for w in range(2):
        shadow=sorted(occ[w,2].values()); cap=shadow[math.ceil(.99*len(shadow))-1]
        def excess(a): return sum(max(0,n-cap) for n in occ[w,a].values())/25
        r['activity'].append({'ceiling':cap,'full':excess(0),'neutral':excess(2),'difference':excess(0)-excess(2)})
    ko=defaultdict(dict); edges={}; rates=[0.]*4; h=defaultdict(Counter); hist=defaultdict(set); sup={}; wlt={}; e24={}; r24=[0.]*4
    for line in Path(f'obs_{seed}.txt').read_text().splitlines():
        s=line.split(); v=list(map(int,s[1:]))
        if s[0]=='V':
            need(v[0]==162 and v[1]==64 and v[2]>0);r['noncommuting_pairs_of_28']=v[2]
        if s[0]=='K':
            a,i,n,p,*delta=v;need(len(delta)==48 and p==70 and i not in ko[a])
            ko[a][i]=(sum(x>0 for x in delta),n/p)
        if s[0]=='E':
            a,b,win,tie,loss=v;need(win+tie+loss==32*162)
            edge=400*math.log10((win+tie/2+.5)/(loss+tie/2+.5))
            rates[a]+=edge/4;rates[b]-=edge/4;edges[a,b]=edge;wlt[f'{a}>{b}']=[win,loss,tie]
        if s[0]=='E24':  # secondary diagnostic, not a gate: W4-M2-like depth 2-4 support only (154 worlds)
            a,b,win,tie,loss=v;need(win+tie+loss==32*154)
            edge=400*math.log10((win+tie/2+.5)/(loss+tie/2+.5));r24[a]+=edge/4;r24[b]-=edge/4;e24[a,b]=edge
        if s[0]=='S':
            e,a,*c=v;need(len(c)==8);sup[f'{e}_{arms[a]}']={d+1:c[2*d]/c[2*d+1] for d in range(4)}
        if s[0]=='H':
            e,a,m,hit,shuf,whole,sw=v
            need(m not in hist[e,a]);hist[e,a].add(m)
            for k,n in zip(('hit','shuf','whole','switch'),(hit,shuf,whole,sw)):h[e,a][k]+=n
    need(len(edges)==6 and len(hist)==15 and all(len(v)==64 for v in hist.values()) and len(sup)==15)
    r['knockout']={}
    for a in range(3):
        need(len(ko[a])==32);ks=sorted(x for x,_ in ko[a].values())
        r['knockout'][arms[a]]=dict(mean=st.mean(ks),topQ=st.mean(ks[-8:]),per_mask_mean=st.mean(y for _,y in ko[a].values()))
    r['rating']=[1000+x-rates[0] for x in rates]
    r['direct']=[edges[i+1,i] for i in range(3)]
    need(len(e24)==6);r['rating_depth2to4']=[1000+x-r24[0] for x in r24];r['direct_depth2to4']=[e24[i+1,i] for i in range(3)]
    r['tournament_wlt']=wlt
    r['support_exact_by_depth']=sup
    r['sealed']={}
    for e,a in sorted(h):
        c=h[e,a];r['sealed'][f'{e}_{arms[a]}']=dict(byte=c['hit']/(64*32*256),whole=c['whole']/(64*32),shuffle=c['shuf']/(64*32*256))
    r['switch_byte']=h[4,0]['switch']/(64*32*256)
def group(f):return ci([f(r) for r in rows])
k={arm:{key:group(lambda r:r['knockout'][arm][key]) for key in ('mean','topQ','per_mask_mean')} for arm in arms}
kc={a:{key:group(lambda r:r['knockout']['full'][key]-r['knockout'][a][key]) for key in ('mean','topQ')} for a in arms[1:]}
rating=[group(lambda r:r['rating'][i]) for i in range(4)]
rd=[group(lambda r:r['rating'][i+1]-r['rating'][i]) for i in range(3)]
direct=[group(lambda r:r['direct'][i]) for i in range(3)]
secondary_depth2to4=dict(rating_differences=[group(lambda r:r['rating_depth2to4'][i+1]-r['rating_depth2to4'][i]) for i in range(3)],
                         direct_edges=[group(lambda r:r['direct_depth2to4'][i]) for i in range(3)])
activity=[group(lambda r:r['activity'][i]['difference']) for i in range(2)]
transfer={k:{v:group(lambda r:100*(r['sealed']['4_full'][v]-r['sealed'][k][v])) for v in ('byte','whole')} for k in ('1_full','0_full','4_static','4_neutral')}
sealed={k:{v:group(lambda r:100*r['sealed'][k][v]) for v in ('byte','whole','shuffle')} for k in rows[0]['sealed']}
shuf=max(x['shuffle'] for r in rows for x in r['sealed'].values())
drift=max(x['max_drift'] for r in rows for x in r['ledger'].values())
receipts=all(len(r['ledger'])==3 and all(x['checks']==100000 and x['ATP_transferred']>0 for x in r['ledger'].values()) for r in rows)
# shortcut / naive baselines on the same sealed bank (seed-independent ones from baselines_w5.json, cohorts from traces)
base=json.loads(Path('baselines_w5.json').read_text())
naive={key:base[key]['exact_byte_pct'] for key in ('wiring_only_zero_operands','identity_y_equals_x','lookup_nearest_trained_world_true_oracle','best_linear_ridge_65','best_linear_ridge_mask_interactions_513')}
naive.update({'gen0_random_cohort':sealed['0_full']['byte']['mean'],'gen1k_full_cohort':sealed['1_full']['byte']['mean'],
              'final_static_cohort':sealed['4_static']['byte']['mean'],'final_neutral_cohort':sealed['4_neutral']['byte']['mean'],
              'final_full_first_clause_only':group(lambda r:100*r['switch_byte'])['mean']})
G1=k['full']['mean']['mean']>8 and k['full']['topQ']['mean']>16 and all(c['lower95']>0 for d in kc.values() for c in d.values())
G2=all(c['lower95']>0 for c in rd+direct)
G3=all(c['lower95']>0 for c in activity)
G4=(all(c['lower95']>0 and c['mean']>=15 for key in ('1_full','0_full','4_static') for c in transfer[key].values())
    and sealed['4_full']['whole']['mean']>=50 and max(naive.values())<5 and shuf<.01)
G5_physical=receipts and drift==0 and shuf<.01
o=dict(protocol_sha256=Path('preregistration_w5c2.sha256').read_text().split()[0] if Path('preregistration_w5c2.sha256').exists() else None,
       bank_commit=Path('bank.commit').read_text().split()[0],seeds_registered=seeds,
       empirical_gate_1_to_4=[G1,G2,G3,G4],gate5_physical_portion=G5_physical,label_shuffle_hard_fail=not shuf<.01,
       max_drift=drift,max_shuffled_fraction=shuf,knockout=k,knockout_paired_advantage=kc,rating=rating,
       rating_differences=rd,direct_edges=direct,secondary_not_gated_elo_depth2to4=secondary_depth2to4,activity=activity,sealed_percent=sealed,transfer_gain_pp=transfer,
       naive_baselines_exact_byte_pct=naive,max_naive_baseline_pct=max(naive.values()),
       analytic_identification_ceiling=base['ANALYTIC_grammar_identification_from_training_worlds'],
       oracle_upper_bounds={key:base[key] for key in base if key.startswith('ORACLE')},
       switch_percent=group(lambda r:100*r['switch_byte']),seeds=rows)
print(json.dumps(o,sort_keys=True,indent=2))
