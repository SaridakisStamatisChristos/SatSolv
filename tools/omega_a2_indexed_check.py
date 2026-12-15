#!/usr/bin/env python3
"""A2 general lane: same-size indexed watches, exact differential traces."""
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
    rng=random.Random(0xA219DE);cases=[]
    u=[(1,),(-1,),(2,),(-2,),(1,2),(1,-2),(-1,2),(-1,-2)]
    for mask in range(256):
        if a.sanitizer and mask%8:continue
        cs=[u[i] for i in range(8) if mask&(1<<i)]
        cases.append(('truth-'+str(mask),2,cs,truth(2,cs),'legacy'))
    for i in range(48 if not a.sanitizer else 12):
        n=rng.randrange(3,9)
        cs=[[rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),rng.randrange(2,min(n,4)+1))] for _ in range(rng.randrange(8,50))]
        for lane in ('legacy','hybrid','modern'):
            cases.append(('random-'+str(i),n,cs,truth(n,cs),lane))
    for p in (4,5,6):
        n,cs=pigeon(p)
        for lane in ('legacy','hybrid','modern'):cases.append(('pigeon-'+str(p),n,cs,False,lane))
    n=10000 if a.sanitizer else 100000
    cases.append(('chain',n,[[1]]+[[-i,i+1] for i in range(1,n)],True,'legacy'))
    rows=[];propagations=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(name,n,cs,sat,lane) in enumerate(cases):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            flags=['--legacy','--experimental-literal-cache'] if lane=='legacy' else ['--experimental-x-hybrid'] if lane=='hybrid' else ['--modern','--modern-reduction','linear']
            arms={}
            for indexed in ((False,True) if i%2==0 else (True,False)):
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                cmd=[str(binary),str(cnf),*flags,'--seed',str(1+i%3),'--proof',str(proof),'--stats-json',str(stats)]
                if indexed:cmd.append('--omega-indexed-watches')
                run=benchmark.run_cmd(cmd,60,0 if a.sanitizer else 4*1024**3)
                assert not run['timed_out'] and not run['crashed'] and run['exit_code']==(10 if sat else 20),(name,lane,indexed,run)
                st=json.loads(stats.read_text())
                assert st['omega_indexed_watches']==int(indexed) and st['compact_path']==0,st
                assert st['proof_bytes']==proof.stat().st_size,st
                if sat:ok,detail=benchmark.verify_sat(Path(__file__).with_name('check_model.py'),cnf,run['stdout'],root)
                else:ok,detail=verify_native_unsat(drat,lrat,cnf,proof,300,st,lane!='legacy')
                assert ok,(name,lane,indexed,detail)
                arms[indexed]={'counters':{k:st[k] for k in COUNTERS},'proof':hashlib.sha256(proof.read_bytes()).hexdigest(),
                    'model':hashlib.sha256(run['stdout'].encode()).hexdigest()}
                if indexed:propagations+=st['propagations']
            assert arms[False]==arms[True],(name,lane,arms)
            rows.append({'case':name,'lane':lane,'sat':sat,'trace':arms[True]})
        assert propagations>=n
        # Reject explicit indexed mode without the literal-value cache.
        r=benchmark.run_cmd([str(binary),str(cnf),'--legacy','--omega-indexed-watches'],10,0 if a.sanitizer else 4*1024**3)
        assert r['exit_code']==2,r
    a.output.write_text(json.dumps({'status':'PASS','pairs':len(rows),'observations':2*len(rows),
        'indexed_propagations':propagations,'sanitizer':a.sanitizer,'binary_sha256':benchmark.sha256(binary),
        'checker_sha256':{'drat':benchmark.sha256(drat),'lrat':benchmark.sha256(lrat)},'rows':rows},indent=2)+'\n')
    print('PASS Omega A2 general indexed watches',len(rows),'exact pairs; propagations',propagations,flush=True)
if __name__=='__main__':main()
