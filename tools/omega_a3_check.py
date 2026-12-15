#!/usr/bin/env python3
"""A3: exact UIP trace and independently certified stronger reason closure."""
import argparse,hashlib,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth
from x_compact_check import pigeon
from omega_a1_check import COUNTERS
from proof_formats import verify_native_unsat

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('binary','drat-trim','lrat-check','output'):p.add_argument('--'+k,type=Path,required=True)
    p.add_argument('--sanitizer',action='store_true')
    a=p.parse_args();binary=a.binary.resolve();drat=a.drat_trim.resolve();lrat=a.lrat_check.resolve()
    rng=random.Random(0xA3C105E);cases=[]
    for i in range(60 if not a.sanitizer else 18):
        n=rng.randrange(4,11);cs=[]
        for _ in range(rng.randrange(2*n,6*n)):
            cs.append([rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),rng.randrange(2,min(n,4)+1))])
        cases.append(('random-'+str(i),n,cs,truth(n,cs),i%3+1))
    for k in (4,5,6):
        n,cs=pigeon(k);cases.append(('pigeon-'+str(k),n,cs,False,1))
    cases.extend([('empty-sat',0,[],True,1),('root-unsat',1,[[1],[-1]],False,1)])
    lanes={'legacy':['--legacy','--no-congruence','--experimental-literal-cache','--omega-indexed-watches'],
           'hybrid':['--experimental-x-hybrid','--omega-indexed-watches'],
           'modern':['--modern','--modern-reduction','linear','--omega-indexed-watches'],
           'compact':['--experimental-x-compact','--omega-compact-watch-cache','--x-compact-gc-clauses','8']}
    rows=[];removals={k:0 for k in lanes};hits={k:0 for k in lanes};conflicts=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(name,n,cs,sat,seed) in enumerate(cases):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            for lane,flags in lanes.items():
                arms={}
                order=('control','scan','closure') if i%2==0 else ('closure','scan','control')
                for arm in order:
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    cmd=[str(binary),str(cnf),*flags,'--seed',str(seed),'--proof',str(proof),'--stats-json',str(stats),
                         '--x-proof-byte-cap',str(2*1024**3)]
                    if arm!='control':cmd.append('--omega-analysis')
                    if arm=='closure':cmd.append('--omega-reason-closure')
                    run=benchmark.run_cmd(cmd,60,0 if a.sanitizer else 4*1024**3)
                    assert not run['timed_out'] and not run['crashed'] and run['exit_code']==(10 if sat else 20),(name,lane,arm,run)
                    st=json.loads(stats.read_text())
                    assert st['omega_analysis']==int(arm!='control') and st['omega_reason_closure']==int(arm=='closure'),st
                    assert st['proof_bytes']==proof.stat().st_size and st['compact_path']==int(lane=='compact'),st
                    assert st['omega_reason_work']<=4096*st['conflicts'],st
                    if arm!='closure':assert not any(st[k] for k in ('omega_reason_work','omega_reason_hits','omega_reason_removed','omega_reason_workspace_bytes')),st
                    if sat:ok,detail=benchmark.verify_sat(Path(__file__).with_name('check_model.py'),cnf,run['stdout'],root)
                    else:ok,detail=verify_native_unsat(drat,lrat,cnf,proof,300,st,lane in ('hybrid','modern'))
                    assert ok,(name,lane,arm,detail)
                    arms[arm]={'counters':{k:st[k] for k in COUNTERS},'proof':hashlib.sha256(proof.read_bytes()).hexdigest(),
                        'model':hashlib.sha256(run['stdout'].encode()).hexdigest(),'reason':{k:st[k] for k in ('omega_reason_work','omega_reason_attempts','omega_reason_hits','omega_reason_removed','omega_reason_budget_stops','omega_reason_workspace_bytes')}}
                    if arm=='closure':
                        removals[lane]+=st['omega_reason_removed'];hits[lane]+=st['omega_reason_hits'];conflicts+=st['conflicts']
                assert arms['control']==arms['scan'],(name,lane,arms)
                rows.append({'case':name,'lane':lane,'sat':sat,'arms':arms})
    assert removals['legacy']>0 and removals['compact']>0 and conflicts>0,(removals,conflicts)
    a.output.write_text(json.dumps({'status':'PASS','exact_pairs':len(rows),'certified_observations':3*len(rows),
        'closure_removals':removals,'memo_hits':hits,'closure_conflicts':conflicts,'sanitizer':a.sanitizer,
        'binary_sha256':benchmark.sha256(binary),'checker_sha256':{'drat':benchmark.sha256(drat),'lrat':benchmark.sha256(lrat)},
        'rows':rows},indent=2)+'\n')
    print('PASS Omega A3',len(rows),'exact pairs;',3*len(rows),'certified observations; removals',removals,'memo hits',hits,flush=True)
if __name__=='__main__':main()
