#!/usr/bin/env python3
"""Independent original-CNF model/DRAT checks for all X feature combinations."""
import argparse,json,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth
from local_walk_check import case

FLAGS=['--experimental-x-restarts','--experimental-x-branch','--experimental-x-cooperate','--experimental-x-retention','--experimental-x-inprocess']
def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];activity={}
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache','--experimental-specialized-hotpath','--experimental-split-probe','--split-probe-start','1','--split-probe-budget','10000','--reduce-interval','1','--walk-start-conflicts','0']
        def execute(n,cs,sat,flags):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],30,4*1024**3)
            assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
            s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
            if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
            else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,30)
            assert ok,d
            for k,v in s.items():
                if k.startswith('x_'):activity[k]=activity.get(k,0)+v
            return s,(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
        for i in [*range(8),*range(16,24)]:
            n,cs=case(i);sat=truth(n,cs)
            for mask in range(32):
                flags=[f for j,f in enumerate(FLAGS) if mask&(1<<j)]
                s,_=execute(n,cs,sat,flags+['--walk-budget','80000'])
                assert s['walk_work']<=80000 and s['walk_attempts']<=8
                if not mask&4:assert s['x_feedback']==s['x_feedback_variables']==s['walk_attempts']==0
                if not mask&8:assert s['x_utility_reductions']==0
                if not mask&16:assert s['x_probe_backoffs']==0
                if not mask&3:assert s['x_mode_switches']==s['x_stable_conflicts']==0
                if s['walk_found']:assert sat and s['walk_best_unsat']==0
                rows.append({'case':i,'mask':mask,'verified':True,'stats':{k:v for k,v in s.items() if k.startswith(('x_','walk_'))}})
            s,x=execute(n,cs,sat,['--walk-budget','0'])
            t,y=execute(n,cs,sat,['--walk-budget','0',FLAGS[2]])
            assert x==y and t['walk_work']==t['walk_attempts']==0
            rows.append({'case':i,'zero_cooperation_identity':True})
        # A denser all-negative result exercises learned-clause retention.
        cs=[[v if m&(1<<(v-1)) else -v for v in range(1,8)] for m in range(128)]
        for flags in ([FLAGS[3]],FLAGS):
            s,_=execute(7,cs,False,[*flags,'--walk-budget','100000'])
            assert s['x_utility_reductions']>0 and s['conflicts']>1
            rows.append({'case':'pressure','flags':flags,'verified':True})
    assert len(rows)==530 and activity['x_utility_reductions']>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'activity':activity},indent=2)+'\n')
    print('PASS X original-CNF model/DRAT checks',len(rows),activity)
if __name__=='__main__':main()
