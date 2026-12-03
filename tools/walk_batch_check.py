#!/usr/bin/env python3
"""Independent CLI model and proof checks for all 16 local-walk option combinations."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache','--experimental-local-walk','--walk-start-conflicts','0']
        options=['--experimental-walk-cache','--experimental-walk-feedback','--experimental-walk-pairs','--experimental-walk-progressive']
        for i in range(24):
            rng=random.Random(26000+i);n=6
            cs=[[1,2],[-1,2],[1,-2],[3,4],[5,6]]
            if i<12:cs.append([-1,-2])
            for _ in range(14):
                c=[v if rng.randrange(2) else -v for v in rng.sample(range(3,7),3)]
                if not any(l>0 for l in c):c[0]=-c[0]
                cs.append(c)
            sat=truth(n,cs);assert sat==(i>=12)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            zero=None
            for budget in (0,80000):
                for mask in range(16):
                    flags=[f for j,f in enumerate(options) if mask&(1<<j)]
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,'--walk-budget',str(budget),*flags],10,4*1024**3)
                    assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                    s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
                    if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                    assert ok,d
                    traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                    assert s['walk_work']<=budget and s['walk_attempts']<=1 and s['walk_pair_moves']<=s['walk_pair_attempts']
                    if budget==0:
                        if mask==0:zero=traj
                        else:assert traj==zero
                        assert s['walk_attempts']==s['walk_feedback_writes']==s['walk_pair_attempts']==0
                    if not mask&2:assert s['walk_feedback_writes']==0
                    if not mask&4:assert s['walk_pair_attempts']==0
                    if not mask&8:assert s['walk_activation_rounds']==s['walk_activated_clauses']==0
                    if s['walk_found']:assert sat and s['walk_best_unsat']==0
                    rows.append({'case':i,'budget':budget,'mask':mask,'verified':True,'work':s['walk_work'],'feedback':s['walk_feedback_writes'],'pairs':s['walk_pair_moves']})
    assert len(rows)==768
    a.output.write_text(json.dumps({'status':'PASS','rows':rows},indent=2)+'\n')
if __name__=='__main__':main()
