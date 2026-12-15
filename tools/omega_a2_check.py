#!/usr/bin/env python3
"""A2 cache candidate: exact traces, truth, independent proof/model, GC and cap."""
import argparse,hashlib,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth
from x_compact_check import pigeon
from omega_a1_check import COUNTERS,cpu

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('binary','drat-trim','output'):p.add_argument('--'+k,type=Path,required=True)
    p.add_argument('--sanitizer',action='store_true')
    a=p.parse_args(); binary=a.binary.resolve(); checker=a.drat_trim.resolve()
    cases=[]; rng=random.Random(0x0A2CA5E)
    u=[(1,),(-1,),(2,),(-2,),(1,2),(1,-2),(-1,2),(-1,-2)]
    for mask in range(256):
        if a.sanitizer and mask%4:continue
        cs=[u[i] for i in range(8) if mask&(1<<i)]
        cases.append(('truth-'+str(mask),2,cs,truth(2,cs),1))
    for i in range(48 if not a.sanitizer else 16):
        n=rng.randrange(3,9)
        cs=[[rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),rng.randrange(2,min(n,4)+1))] for _ in range(rng.randrange(8,48))]
        cases.append(('random-'+str(i),n,cs,truth(n,cs),1+i%3))
    for p in (4,5,6):
        n,cs=pigeon(p);cases.append(('pigeon-'+str(p),n,cs,False,1))
    n=10000 if a.sanitizer else 100000
    cases.append(('chain',n,[[1]]+[[-i,i+1] for i in range(1,n)],True,1))
    cases.append(('satisfied-binary',3,[[1],[2],[-1,2],[-2,3]],True,1))
    rows=[]; hit=binary_hits=gc=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(name,n,cs,sat,seed) in enumerate(cases):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            arms={}
            for cached in ((False,True) if i%2==0 else (True,False)):
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                cmd=[str(binary),str(cnf),'--experimental-x-compact','--seed',str(seed),
                     '--x-compact-gc-clauses','8','--x-proof-byte-cap',str(2*1024**3),
                     '--proof',str(proof),'--stats-json',str(stats),'--profile-core']
                if cached:cmd.append('--omega-compact-watch-cache')
                before=cpu()
                rec=benchmark.run_cmd(cmd,60,0 if a.sanitizer else 4*1024**3)
                cpu_seconds=cpu()-before
                assert not rec['timed_out'] and not rec['crashed'] and rec['exit_code']==(10 if sat else 20),(name,cached,rec)
                st=json.loads(stats.read_text())
                assert st['compact_watch_cache']==int(cached) and st['compact_path']==1,st
                assert st['proof_bytes']==proof.stat().st_size,st
                if sat:ok,detail=benchmark.verify_sat(Path(__file__).with_name('check_model.py'),cnf,rec['stdout'],root)
                else:ok,detail=benchmark.verify_unsat(checker,cnf,proof,300)
                assert ok,(name,cached,detail)
                if cached:
                    hit+=st['compact_cached_hits'];binary_hits+=st['compact_cached_binary'];gc+=st['compact_gc_cycles']
                else:assert st['compact_cache_bytes']==st['compact_cached_hits']==st['compact_cached_binary']==0
                arms[cached]={'counters':{k:st[k] for k in (*COUNTERS,'watch_visits','binary_edges_scanned','blocker_hits','compact_gc_cycles','compact_gc_literals','compact_minimized_literals')},
                    'proof':hashlib.sha256(proof.read_bytes()).hexdigest(),'model':hashlib.sha256(rec['stdout'].encode()).hexdigest(),
                    'cpu_seconds':cpu_seconds,'storage_bytes':st['compact_storage_bytes'],'cache_bytes':st['compact_cache_bytes'],'cached_hits':st['compact_cached_hits'],'cached_binary':st['compact_cached_binary']}
            off,on=arms[False],arms[True]
            assert off['counters']==on['counters'] and off['proof']==on['proof'] and off['model']==on['model'],(name,off,on)
            assert on['storage_bytes']==off['storage_bytes']+on['cache_bytes'],(name,off,on)
            rows.append({'case':name,'sat':sat,'control':off,'candidate':on})
        assert hit>0 and binary_hits>0 and gc>0,(hit,binary_hits,gc)
        # Exact proof cap and unprofiled specialized hotpath.
        cnf.write_text('p cnf 1 2\n1 0\n-1 0\n')
        for cap in (1,2):
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            cmd=[str(binary),str(cnf),'--experimental-x-compact','--omega-compact-watch-cache','--x-proof-byte-cap',str(cap),'--proof',str(proof),'--stats-json',str(stats)]
            rec=benchmark.run_cmd(cmd,60,0 if a.sanitizer else 4*1024**3)
            st=json.loads(stats.read_text())
            assert rec['exit_code']==(0 if cap==1 else 20) and st['proof_bytes']<=cap and st['proof_budget_stop']==int(cap==1),(rec,st)
            assert not any(st['profile_ns'].values()) and st['compact_cached_hits']==st['compact_cached_binary']==0,st
            if cap==2:assert benchmark.verify_unsat(checker,cnf,proof,300)[0]
    a.output.write_text(json.dumps({'status':'PASS','pairs':len(rows),'observations':2*len(rows),
        'cached_satisfied_watch_hits':hit,'cached_binary_actions':binary_hits,'gc_cycles':gc,
        'binary_sha256':benchmark.sha256(binary),'checker_sha256':benchmark.sha256(checker),'sanitizer':a.sanitizer,'rows':rows},indent=2)+'\n')
    print('PASS Omega A2',len(rows),'exact pairs; cached hits',hit,'binary actions',binary_hits,'GC',gc,flush=True)
if __name__=='__main__':main()
