#!/usr/bin/env python3
"""Original-formula certification of bounded conflict-clause reachability minimization."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def fixture(i):
    rng=random.Random(21000+i)
    n=8
    # Signed implication chains plus random clauses; duplicates are removed.
    rows=[[-1,2],[-2,3],[-3,4],[-5,6],[-6,7]]
    if i>=24:
        # Unsatisfiable subformula with no root units.
        for mask in range(16):
            rows.append([v if mask&(1<<(v-5)) else -v for v in range(5,9)])
    else:
        for _ in range(25):
            c=[v if rng.randrange(2) else -v for v in rng.sample(range(1,n+1),3)]
            if not any(l>0 for l in c):c[0]=-c[0]
            rows.append(c)
    order=list(range(1,n+1));rng.shuffle(order)
    signs=[rng.choice([-1,1]) for _ in order]
    rows=[[(1 if l>0 else -1)*order[abs(l)-1]*signs[abs(l)-1] for l in c] for c in rows]
    rng.shuffle(rows)
    return n,rows

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];removed=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache']
        for i in range(48):
            n,cs=fixture(i);sat=truth(n,cs);assert sat==(i<24)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            baseline=None
            for name,flags in [('baseline',[]),('zero',['--experimental-reach-minimize','--reach-minimize-start','0','--reach-minimize-budget','0']),('candidate',['--experimental-reach-minimize','--reach-minimize-start','0','--reach-minimize-budget','96'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],10,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name=='zero':assert traj==baseline and s['reach_minimize_attempts']==s['reach_minimize_work']==s['reach_minimize_removed']==0
                if name=='candidate':
                    assert s['reach_minimize_work']<=96*s['conflicts']
                    removed+=s['reach_minimize_removed']
                row={'case':i,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'removed':s['reach_minimize_removed'],'work':s['reach_minimize_work']}
                rows.append(row);print('REACH_MINIMIZE_RESULT '+json.dumps(row),flush=True)
    assert len(rows)==144
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'removed':removed},indent=2)+'\n')
if __name__=='__main__':main()
