#!/usr/bin/env python3
"""Certify covering rescue and fallback through the real CLI and checker."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

DIRECT='--experimental-exact-cover'
GUIDED='--experimental-exact-cover-guided'
HOT='--experimental-specialized-hotpath'
TICK='--experimental-walk-tick-trigger'
RED='--experimental-walk-reduced'
def fixture(i):
    rng=random.Random(42000+i)
    n=6
    cs=[[1,2],[1,3],[2,3],[-1,-2],[-1,-3],[4,5,6]]
    if i>=12:cs.extend([[1],[2]])
    for _ in range(10):
        row=rng.sample(range(1,n+1),rng.choice((1,2,3)))
        cs.append(row if any(v in (2,3,4,5,6) for v in row) else [2,3])
    if i%2:cs=[[-l for l in c] for c in cs]
    return n,cs

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];activity=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache',HOT,TICK,'--walk-start-ticks','0']
        for i in range(30):
            n,cs=fixture(i)
            if i>=24:cs=[[1,2],[-1,2],[1,-2],[-1,-2],[3,4,5]]
            sat=truth(n,cs);assert sat==(i<12),(i,cs)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            for reduced in (False,True):
                base=None
                for budget in (0,100000):
                    for mode in ('control','direct','guided'):
                        flags=common+(['--experimental-walk-reduced'] if reduced else [])+['--walk-budget',str(budget)]
                        if mode!='control':flags+=[DIRECT if mode=='direct' else GUIDED]
                        proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                        r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*flags],10,4*1024**3)
                        assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                        s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
                        if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                        else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                        assert ok,d
                        traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                        assert s['walk_work']<=budget and s['exact_work']<=s['walk_work']
                        if mode=='direct':assert s['exact_hint_work']==s['exact_hint_found']==s['exact_restricted_found']==0
                        assert s['exact_hint_work']<=s['exact_work']
                        if s['exact_exhausted']:assert not sat and not s['exact_found']
                        if not budget:
                            if mode=='control':base=traj
                            else:assert traj==base
                        if mode=='control' or not budget:
                            assert not any(v for k,v in s.items() if k.startswith('exact_'))
                        if s['exact_found']:
                            assert sat and s['exact_eligible']==1 and s['exact_min_uncovered']==0 and s['walk_found']==1
                            activity+=1
                        if i>=24:assert s['exact_eligible']==s['exact_found']==0
                        rows.append({'case':i,'budget':budget,'reduced':reduced,'mode':mode,'verified':True,
                            'stats':{k:v for k,v in s.items() if k.startswith(('walk_','exact_'))}})
        # Direct support-filter witness must exercise actual inference via
        # the CLI, not merely finish in the generic fallback.
        cs=[[1,2],[3,4],[-1,-3],[-1,-4]]
        cnf.write_text('p cnf 4 4\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
        proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
        r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,DIRECT,'--walk-budget','100000'],10,4*1024**3)
        assert not r['timed_out'] and not r['crashed'] and r['exit_code']==10,r
        s=json.loads(stats.read_text());ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root);assert ok,d
        assert s['exact_eligible']==s['exact_found']==1 and s['exact_exclusions']>0 and s['exact_nodes']>0 and s['exact_hint_found']==0,s
        rows.append({'case':'direct-support','verified':True,'stats':{k:v for k,v in s.items() if k.startswith(('walk_','exact_'))}})
    assert len(rows)==361 and activity>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'exact_solves':activity},indent=2)+'\n')
if __name__=='__main__':main()
