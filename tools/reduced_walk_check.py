#!/usr/bin/env python3
"""Independent CLI checks for the second-stage rescue, original model and proof identity."""
import argparse,json,tempfile
from pathlib import Path
import benchmark
from local_walk_check import case
from exhaustive_check import truth

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];rescued=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache',
                '--experimental-local-walk','--walk-start-conflicts','0','--walk-budget','1']
        for i in range(28):
            n,cs=case(i);sat=truth(n,cs);assert sat==(i<16)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            baseline=None
            for name,flags in [('baseline',[]),('zero',['--experimental-reduced-walk','--reduced-walk-budget','0']),('candidate',['--experimental-reduced-walk','--reduced-walk-budget','80000','--reduced-walk-eliminate-budget','80000'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],10,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name=='zero':assert traj==baseline and s['reduced_walk_attempts']==s['reduced_walk_work']==s['reduced_walk_found']==0
                if name=='candidate':
                    assert s['walk_attempts']==1 and s['walk_found']==0 and s['reduced_walk_attempts']==1
                    assert s['reduced_walk_elimination_work']<=80000 and s['reduced_walk_work']<=80000
                    if not sat:assert s['reduced_walk_found']==0 and traj==baseline
                    if s['reduced_walk_found']:
                        assert sat and s['reduced_walk_eliminated']>0
                        rescued+=1
                    if i==0:assert s['reduced_walk_found']==1
                row={'case':i,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'reduced_walk_found':s['reduced_walk_found'],'eliminated':s['reduced_walk_eliminated']}
                rows.append(row);print('REDUCED_WALK_RESULT '+json.dumps(row),flush=True)
    assert rescued>=1 and len(rows)==84
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'rescued':rescued},indent=2)+'\n')
if __name__=='__main__':main()
