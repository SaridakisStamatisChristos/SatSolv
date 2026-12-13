#!/usr/bin/env python3
"""Independent model/proof checks, disabled identity and tick accounting."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth
from local_walk_check import case
from v41_fixed_patch import CAP, ANCHOR, INSERT

HOT='--experimental-specialized-hotpath'
TICK='--experimental-walk-tick-trigger'
RED='--experimental-walk-reduced'
def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];reduced=0;reduced_models=0
    assert CAP==100000 and 'SolveResult::Unknown' in INSERT and INSERT.count('while (true)')==1 and 'if (timed_out()) {' in ANCHOR and 'if (timed_out()) {' in INSERT
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--experimental-fast-core','--experimental-literal-cache','--experimental-local-walk','--walk-start-conflicts','0','--walk-start-ticks','0']
        def execute(flags,n,cs):
            sat=truth(n,cs)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*flags],10,4*1024**3)
            assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
            s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
            if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
            else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
            assert ok,d
            return s,(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
        for i in range(28):
            n,cs=case(i)
            # Signed equivalence chains exercise original-coordinate restoration.
            if i<16:
                cs=cs+[[-1,n+1],[1,-(n+1)],[-(n+1),-(n+2)],[n+1,n+2]]
                n+=2
            base=None
            for budget in (0,100000):
                for mask in range(8):
                    flags=[f for j,f in enumerate((HOT,TICK,RED)) if mask&(1<<j)]
                    s,traj=execute(common+['--walk-budget',str(budget)]+flags,n,cs)
                    assert s['walk_work']<=budget and s['walk_attempts']<=1
                    if budget==0:
                        if mask==0:base=traj
                        else:assert traj==base
                        assert s['walk_attempts']==s['walk_search_ticks']==s['walk_reduced_rounds']==0
                    if not mask&2:assert s['walk_search_ticks']==0
                    if not mask&4:assert s['walk_reduced_rounds']==s['walk_original_checks']==0
                    if s['walk_found']:assert truth(n,cs) and s['walk_best_unsat']==0
                    reduced+=s['walk_reduced_rounds'];reduced_models+=int(bool(s['walk_reduced_rounds'] and s['walk_found']))
                    rows.append({'case':i,'budget':budget,'mask':mask,'verified':True,'stats':{k:v for k,v in s.items() if k.startswith('walk_')}})
        # Exact trajectory and proof identity with telemetry or optional
        # analysis features active: specialized dispatch must fall back.
        for mode in ([],['--experimental-fast-bcp'],['--experimental-literal-cache'],['--experimental-literal-cache','--telemetry'],['--experimental-dynamic-lbd','--experimental-reason-bump','--experimental-recent-use']):
            cs=[[v if m&(1<<(v-1)) else -v for v in range(1,7)] for m in range(64)]
            args=['--no-congruence','--walk-budget','0',*mode]
            s,x=execute(args,6,cs);t,y=execute(args+[HOT],6,cs)
            assert x==y
            for k in ('watch_visits','blocker_hits','lbd_improvements','recent_use_kept'):
                assert s[k]==t[k],k
            rows.append({'case':'hotpath-fallback','mode':mode,'verified':True})
        # Tick scheduling has deterministic charge, including early conflict.
        for threshold in (0,8,32):
            observed=None
            for deadline in ('10','20'):
                s,x=execute(['--no-congruence','--experimental-fast-core','--experimental-literal-cache',HOT,TICK,'--walk-start-ticks',str(threshold),'--walk-budget','80000','--time-limit',deadline],6,cs)
                assert s['walk_attempts']==1 and s['walk_trigger_kind']==3 and s['walk_search_ticks']>=threshold and not s['walk_found']
                now=(s['walk_search_ticks'],s['walk_trigger_conflicts'],s['walk_work'],s['walk_flips'],x)
                if observed is not None:assert now==observed
                observed=now
                rows.append({'case':'tick','threshold':threshold,'deadline':deadline,'verified':True})
    assert len(rows)==459 and reduced>0 and reduced_models>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'reduced_rounds':reduced,'reduced_models':reduced_models},indent=2)+'\n')
if __name__=='__main__':main()
