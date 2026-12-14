#!/usr/bin/env python3
"""Independent forced-GC, minimization, proof-ceiling and small-route checks."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth
from x_compact_check import pigeon
from proof_formats import verify_native_unsat

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--failure-dir',type=Path)
    p.add_argument('--sanitizer',action='store_true',help='ASan shadow memory requires no RLIMIT_AS; diagnostic tests only')
    for flag in ('binary','drat-trim','lrat-check','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];rng=random.Random(0x58485942)
    rootrepo=Path(__file__).resolve().parents[1]
    flags=json.loads((rootrepo/'evidence/core-x-baseline.json').read_text())['flags']+['--x-walk-decision-gap','131072']
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        checker=Path(__file__).resolve().parent/'check_model.py'
        def formula(n,cs):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
        def run(options,expected,label):
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--seed','1',*options],30,0 if a.sanitizer else 4*1024**3)
            assert not r['timed_out'] and not r['crashed'] and r['exit_code']==expected,(label,r)
            s=json.loads(stats.read_text());assert s['proof_bytes']==(proof.stat().st_size if proof.is_file() else 0),s
            if expected==10:ok,d=benchmark.verify_sat(checker,cnf,r['stdout'],root)
            elif expected==20:ok,d=verify_native_unsat(a.drat_trim.resolve(),a.lrat_check.resolve(),cnf,proof,30,s,True)
            else:ok,d=r['stdout'].strip()=='s UNKNOWN',r
            if not ok and a.failure_dir:
                a.failure_dir.mkdir(parents=True,exist_ok=True)
                (a.failure_dir/'original.cnf').write_bytes(cnf.read_bytes())
                if proof.exists():(a.failure_dir/'proof.drat').write_bytes(proof.read_bytes())
                (a.failure_dir/'failure.json').write_text(json.dumps({'case':label,'options':options,'expected':expected,'run':r,'stats':s,'verification':d},indent=2,default=str)+'\n')
            assert ok,(label,d)
            rows.append({'case':label,'exit':expected,'stats':s,'verified':expected in (10,20)})
            return s,(r['stdout'],proof.read_bytes() if proof.exists() else b'')
        gc=deleted=minimized=0
        # Exact failure in run 49158070765: PHP(5,4), 20 variables/45 clauses.
        for holes in (4,3,5,6):
            n,cs=pigeon(holes+1);formula(n,cs)
            s,_=run(['--experimental-x-compact','--x-compact-gc-clauses','8'],20,'forced-pigeonhole')
            if holes==4:assert s['compact_gc_cycles']>0 and s['deleted_learnt_clauses']>0,'original counterexample must exercise actual deletion'
            gc+=s['compact_gc_cycles'];deleted+=s['deleted_learnt_clauses'];minimized+=s['compact_minimized_literals']
        for i in range(96):
            n=rng.randrange(3,9)
            cs=[[rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),3)] for _ in range(rng.randrange(12,48))]
            formula(n,cs);expected=10 if truth(n,cs) else 20
            s,_=run(['--experimental-x-compact','--x-compact-gc-clauses','2'],expected,'forced-random')
            gc+=s['compact_gc_cycles'];deleted+=s['deleted_learnt_clauses'];minimized+=s['compact_minimized_literals']
        assert gc>0 and deleted>0 and minimized>0,(gc,deleted,minimized)
        for n,cs in [(2,[[1],[-1]]),(3,[[1,2],[-1,3],[-2,-3]]),pigeon(4)]:
            formula(n,cs);expected=10 if truth(n,cs) else 20
            old,trace=run(flags+['--x-proof-byte-cap','2147483648'],expected,'explicit-small')
            new,hybrid_trace=run(['--experimental-x-hybrid'],expected,'hybrid-small')
            assert new['hybrid_route']==1 and new['compact_path']==0 and trace==hybrid_trace
            for key in ('conflicts','decisions','propagations','restarts','proof_bytes'):assert old[key]==new[key],key
        # M5.3 opt-in combined dispatcher must be trace-identical to the
        # exact explicit M5.2 arm on the X route. Baseline remains unchanged.
        combined=['--experimental-x-hybrid','--experimental-x-hybrid-combined']
        explicit=flags+['--experimental-x-retention','--experimental-deep-minimize','--x-proof-byte-cap','2147483648']
        for i in range(64):
            n=rng.randrange(3,9)
            cs=[[rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),3)] for _ in range(rng.randrange(12,48))]
            formula(n,cs);expected=10 if truth(n,cs) else 20
            old,trace=run(explicit,expected,'combined-explicit')
            new,actual=run(combined,expected,'combined-hybrid')
            assert new['hybrid_route']==1 and new['hybrid_combined_active']==1 and trace==actual
            for key in ('conflicts','decisions','propagations','restarts','proof_bytes','x_utility_reductions','deep_minimize_removed'):
                assert old[key]==new[key],key
        formula(1,[[1],[-1]])
        for options in (['--experimental-x-compact'],['--no-congruence'],['--experimental-x-hybrid'],combined):
            s,_=run(options+['--x-proof-byte-cap','1'],0,'proof-budget')
            assert s['proof_budget_stop']==1 and s['proof_bytes']<=1
        # A binary DRAT empty-clause record occupies exactly two bytes.
        s,_=run(['--experimental-x-compact','--x-proof-byte-cap','2'],20,'proof-budget-exact')
        assert s['proof_bytes']==2 and s['proof_budget_stop']==0
        # Trigger the actual Hybrid selector with a synthetic header at its
        # 1.5 GiB estimate boundary. Empty clause avoids huge model output.
        # This is a correctness diagnostic, not a competition measurement.
        formula(12*1024**2,[[]])
        s,_=run(['--experimental-x-hybrid'],20,'hybrid-compact-route')
        assert s['hybrid_route']==2 and s['compact_path']==1
        assert s['hybrid_estimated_bytes']>=1536*1024**2 and s['hybrid_combined_active']==0
        t,_=run(combined,20,'combined-compact-route')
        assert t['hybrid_route']==2 and t['compact_path']==1 and t['hybrid_combined_active']==0
        for key in ('conflicts','decisions','propagations','restarts','proof_bytes','compact_gc_cycles'):
            assert s[key]==t[key],key
        # Output paths must never alias the input or each other. Validate
        # preservation of original bytes for every native mode.
        formula(1,[[1],[-1]])
        original=cnf.read_bytes()
        for bad in (['--experimental-x-hybrid-combined'],['--experimental-x-compact','--experimental-x-hybrid-combined'],combined+['--experimental-x-retention']):
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),*bad],30,0 if a.sanitizer else 4*1024**3)
            assert r['exit_code']==2 and not r['stdout'].strip(),r
            rows.append({'case':'combined-invalid-flags','exit':2,'verified':False})
        alias=root/'hardlink.cnf'
        alias.hardlink_to(cnf)
        collision=root/'same-output'
        for flags in ([],['--experimental-x-compact'],['--experimental-x-hybrid'],combined):
            for options in (['--proof',str(cnf)],['--proof',str(alias)],
                            ['--stats-json',str(cnf)],['--stats-json',str(alias)],
                            ['--proof',str(collision),'--stats-json',str(collision)]):
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),*flags,*options],30,0 if a.sanitizer else 4*1024**3)
                assert r['exit_code']==2 and not r['stdout'].strip() and cnf.read_bytes()==original and not collision.exists(),r
                rows.append({'case':'output-alias-rejected','exit':2,'verified':False})
        # Requested statistics IO failure must not publish a definitive result.
        for flags in ([],['--experimental-x-compact'],['--experimental-x-hybrid'],combined):
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),*flags,'--stats-json',str(root/'missing-dir'/'stats.json')],30,0 if a.sanitizer else 4*1024**3)
            assert r['exit_code']==3 and not r['stdout'].strip(),r
            rows.append({'case':'stats-io-failure','exit':3,'verified':False})
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'gc_cycles':gc,'deleted':deleted,'minimized':minimized},indent=2)+'\n')
    print('PASS hybrid certification',len(rows),'observations;',gc,'GC cycles;',deleted,'deleted;',minimized,'minimized literals')
if __name__=='__main__':main()
