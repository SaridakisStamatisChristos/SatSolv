#!/usr/bin/env python3
"""Independent model/DRAT checks and work-matched feedback ablation."""
import argparse,json,tempfile
from pathlib import Path
import benchmark
from local_walk_check import case
from exhaustive_check import truth

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache','--experimental-specialized-hotpath']
        off='--experimental-x-no-feedback';on='--experimental-x-cooperate'
        def execute(n,cs,sat,flags):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],30,4*1024**3)
            assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
            s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
            if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
            else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,30)
            assert ok,d
            if off in flags:assert s['x_feedback']==s['x_feedback_variables']==0
            return s,(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
        for i in [*range(8),*range(16,24)]:
            n,cs=case(i);sat=truth(n,cs)
            s,x=execute(n,cs,sat,[]);t,y=execute(n,cs,sat,[off])
            assert x==y,'inactive ablation changed behavior'
            u,x=execute(n,cs,sat,[on,'--walk-budget','0']);v,y=execute(n,cs,sat,[on,off,'--walk-budget','0'])
            assert x==y and v['walk_work']==v['walk_attempts']==0
            w,_=execute(n,cs,sat,[on,off,'--walk-start-conflicts','0','--walk-budget','80000'])
            assert w['walk_work']<=80000 and w['walk_attempts']<=8
            rows.append({'case':i,'verified':True,'ablation_stats':w})
        # Same independently proof-checked witness as activation diagnostics.
        cs=[[1,2],[1,-2],[-1,2],[-1,-2]]
        for v in range(3,35,2):cs.extend([[-v,-v-1],[-v,v+1]])
        flags=[on,'--walk-start-conflicts','0','--walk-budget','80000']
        s,_=execute(34,cs,False,flags);t,_=execute(34,cs,False,flags+[off])
        assert s['x_feedback']>0 and s['x_feedback_variables']>0,s
        assert s['walk_attempts']==t['walk_attempts']==1
        for k in ('walk_work','walk_flips','walk_initial_unsat','walk_best_unsat','walk_found'):
            assert s[k]==t[k],(k,s[k],t[k])
        rows.append({'case':'feedback_witness','verified':True,'feedback':s,'ablation':t})
    a.output.write_text(json.dumps({'status':'PASS','rows':rows},indent=2)+'\n')
    print('PASS feedback causal ablation',len(rows),'fixtures; 82 independently checked outcomes')
if __name__=='__main__':main()
