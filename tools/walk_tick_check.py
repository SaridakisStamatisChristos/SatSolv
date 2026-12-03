#!/usr/bin/env python3
"""Independent BCP-work activation, deadline independence and zero-budget identity."""
import argparse,json,tempfile
from pathlib import Path
import benchmark

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        cs=[[v if mask&(1<<(v-1)) else -v for v in range(1,7)] for mask in range(64)]
        cnf.write_text('p cnf 6 64\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache']
        for target in (0,8,32):
            baseline=None;observed=None
            for name,flags in [('baseline',[]),('zero',['--experimental-walk-tick-trigger','--walk-start-ticks',str(target),'--walk-budget','0']),('first',['--experimental-walk-tick-trigger','--walk-start-ticks',str(target),'--walk-budget','80000','--time-limit','10']),('second',['--experimental-walk-tick-trigger','--walk-start-ticks',str(target),'--walk-budget','80000','--time-limit','20'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],25,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==20,r
                s=json.loads(stats.read_text());ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10);assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                else:assert traj==baseline
                if name in ('baseline','zero'):assert s['walk_attempts']==s['walk_search_ticks']==s['walk_trigger_kind']==0
                else:
                    assert s['walk_attempts']==1 and s['walk_trigger_kind']==3 and s['walk_trigger_ticks']>=target
                    assert s['walk_trigger_ticks']==s['walk_search_ticks'] and s['walk_work']<=80000 and not s['walk_found']
                    observed_now=tuple(s[k] for k in ('walk_trigger_ticks','walk_trigger_conflicts','walk_work','walk_flips','walk_initial_unsat','walk_best_unsat'))
                    if name=='first':observed=observed_now
                    else:assert observed==observed_now
                rows.append({'target':target,'arm':name,'verified':True,'ticks':s['walk_trigger_ticks'],'kind':s['walk_trigger_kind']})
    assert len(rows)==12
    a.output.write_text(json.dumps({'status':'PASS','rows':rows},indent=2)+'\n')
if __name__=='__main__':main()
