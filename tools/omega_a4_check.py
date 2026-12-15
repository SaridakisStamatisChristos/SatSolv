#!/usr/bin/env python3
"""A4 chronological incremental replay: independent native truth/certificate checks."""
import argparse,hashlib,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth
from x_compact_check import pigeon
from proof_formats import verify_native_unsat

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('binary','drat-trim','lrat-check','output'):p.add_argument('--'+k,type=Path,required=True)
    p.add_argument('--sanitizer',action='store_true')
    a=p.parse_args();binary=a.binary.resolve();drat=a.drat_trim.resolve();lrat=a.lrat_check.resolve()
    rng=random.Random(0xA4C0DE);cases=[]
    for i in range(50 if not a.sanitizer else 16):
        n=rng.randrange(4,11);cs=[]
        for _ in range(rng.randrange(2*n,6*n)):
            cs.append([rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),rng.randrange(2,min(n,4)+1))])
        cases.append(('random-'+str(i),n,cs,truth(n,cs),i%3+1))
    for k in (4,5,6):
        n,cs=pigeon(k);cases.append(('pigeon-'+str(k),n,cs,False,1))
    # Harder-than-exhaustive inputs: each arm independently certified,
    # then compare verdicts. No unverified producer is a truth oracle.
    for i in range(8 if not a.sanitizer else 3):
        n=32;cs=[[rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),3)] for _ in range(144)]
        cases.append(('random-3sat-'+str(i),n,cs,None,1+i%3))
    lanes={'chrono':['--legacy','--no-congruence','--modern-feature','chrono','--modern-chrono-gap','1','--experimental-literal-cache'],
           'integrated':['--modern','--modern-chrono-gap','1','--omega-indexed-watches','--omega-analysis','--omega-reason-closure']}
    rows=[];skipped=uses=fallbacks=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(name,n,cs,sat,seed) in enumerate(cases):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            for lane,flags in lanes.items():
                arms={}
                for on in ((False,True) if i%2==0 else (True,False)):
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    cmd=[str(binary),str(cnf),*flags,'--seed',str(seed),'--proof',str(proof),'--stats-json',str(stats),
                         '--x-proof-byte-cap',str(2*1024**3)]
                    if on:cmd.append('--omega-chrono-replay')
                    run=benchmark.run_cmd(cmd,60,0 if a.sanitizer else 4*1024**3)
                    assert not run['timed_out'] and not run['crashed'] and run['exit_code'] in (10,20),(name,lane,on,run)
                    actual=run['exit_code']==10
                    assert sat is None or actual==sat,(name,lane,on,actual,sat)
                    st=json.loads(stats.read_text())
                    assert st['omega_chrono_replay']==int(on) and st['compact_path']==0,st
                    assert st['proof_bytes']==proof.stat().st_size,st
                    if actual:ok,detail=benchmark.verify_sat(Path(__file__).with_name('check_model.py'),cnf,run['stdout'],root)
                    else:ok,detail=verify_native_unsat(drat,lrat,cnf,proof,300,st,lane=='integrated')
                    assert ok,(name,lane,on,detail)
                    keys=('omega_replay_skipped','omega_replay_uses','omega_replay_fallbacks','omega_replay_invalidations','omega_replay_checkpoints','omega_replay_workspace_bytes')
                    if on:
                        skipped+=st['omega_replay_skipped'];uses+=st['omega_replay_uses'];fallbacks+=st['omega_replay_fallbacks']
                    else:assert not any(st[k] for k in keys),st
                    arms[str(on)]={'sat':actual,'proof_sha256':hashlib.sha256(proof.read_bytes()).hexdigest(),
                        'propagations':st['propagations'],'conflicts':st['conflicts'],'replay':{k:st[k] for k in keys}}
                assert arms['False']['sat']==arms['True']['sat'],(name,lane,arms)
                rows.append({'case':name,'lane':lane,'arms':arms})
        # No silent activation on the default nonchronological or Compact lane.
        for flags in (['--legacy'],['--experimental-x-compact']):
            run=benchmark.run_cmd([str(binary),str(cnf),*flags,'--omega-chrono-replay'],10,0 if a.sanitizer else 4*1024**3)
            assert run['exit_code']==2,run
    assert skipped>0 and uses>0 and fallbacks>0,(skipped,uses,fallbacks)
    a.output.write_text(json.dumps({'status':'PASS','pairs':len(rows),'certified_observations':2*len(rows),
        'skipped_trail_events':skipped,'replay_uses':uses,'fallbacks':fallbacks,'sanitizer':a.sanitizer,
        'binary_sha256':benchmark.sha256(binary),'checker_sha256':{'drat':benchmark.sha256(drat),'lrat':benchmark.sha256(lrat)},
        'rows':rows},indent=2)+'\n')
    print('PASS Omega A4',len(rows),'certified pairs; skipped',skipped,'uses',uses,'fallbacks',fallbacks,flush=True)
if __name__=='__main__':main()
