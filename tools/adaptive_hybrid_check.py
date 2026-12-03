#!/usr/bin/env python3
"""Exercise private reduced, exact repair, repeated and probabilistic lanes."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];reduced=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--experimental-fast-core','--experimental-literal-cache','--experimental-local-walk','--walk-start-conflicts','0','--walk-start-ticks','0']
        options=['--experimental-walk-reduced','--experimental-walk-repair','--experimental-walk-adaptive','--experimental-walk-probabilistic']
        for i in range(24):
            rng=random.Random(37040+i);n=8
            cs=[[1,2],[-1,2],[1,-2],[-1,3],[1,-3],[-3,4],[3,-4],[5,6],[7,8]]
            if i>=12:cs.append([-1,-2])
            signs=[rng.choice([-1,1]) for _ in range(n)]
            cs=[[l*signs[abs(l)-1] for l in c] for c in cs];rng.shuffle(cs)
            sat=truth(n,cs);assert sat==(i<12)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            zero=None
            for budget in (0,100000):
                for mask in range(16):
                    flags=[f for j,f in enumerate(options) if mask&(1<<j)]
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,'--walk-budget',str(budget),*flags],10,4*1024**3)
                    assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                    s=json.loads(stats.read_text())
                    if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                    assert ok,d
                    traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                    assert s['walk_work']<=budget and s['walk_attempts']<=(4 if mask&4 else 1)
                    assert s['walk_snapshot_work']+s['walk_repair_work']<=s['walk_work']
                    if budget==0:
                        if mask==0:zero=traj
                        else:assert traj==zero
                        assert s['walk_attempts']==s['walk_repair_attempts']==s['walk_reduced_rounds']==0
                    if not mask&1:assert s['walk_reduced_rounds']==s['walk_original_checks']==0
                    if not mask&2:assert s['walk_repair_attempts']==0
                    if s['walk_found']:assert sat
                    reduced+=s['walk_reduced_rounds']
                    rows.append({'case':i,'budget':budget,'mask':mask,'verified':True,'stats':{k:v for k,v in s.items() if k.startswith('walk_')}})
        # A nonunit inconsistent cube cannot return a SAT model from repair.
        # The independent proof checker must accept the eventual CDCL proof.
        cs=[[v if mask&(1<<(v-1)) else -v for v in range(1,7)] for mask in range(64)]
        cnf.write_text('p cnf 6 64\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
        proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
        args=['--no-congruence','--experimental-fast-core','--experimental-literal-cache','--experimental-walk-adaptive','--experimental-walk-repair','--experimental-walk-probabilistic','--walk-start-ticks','0','--walk-budget','100000']
        r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*args],10,4*1024**3)
        assert not r['timed_out'] and not r['crashed'] and r['exit_code']==20,r
        s=json.loads(stats.read_text());ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10);assert ok,d
        assert 2<=s['walk_attempts']<=4 and s['walk_repair_attempts']>0 and s['walk_work']<=100000 and not s['walk_found'],s
        rows.append({'case':'repeated-unsat-cube','verified':True,'stats':{k:v for k,v in s.items() if k.startswith('walk_')}})
    assert len(rows)==769 and reduced>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows},indent=2)+'\n')
if __name__=='__main__':main()
