#!/usr/bin/env python3
"""Verify original models, DRAT, shared rescue budget and checkpoint capture."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def case(i):
    rng=random.Random(23000+i);n=6
    if i<12:
        rows=[[v if mask&(1<<(v-1)) else -v for v in range(1,n+1)] for mask in range(1<<n)]
    else:
        rows=[[-1,-2],[1,2],[3,4],[5,6]]
        for _ in range(18):
            c=[v if rng.randrange(2) else -v for v in rng.sample(range(1,n+1),3)]
            planted={1,-2,3,4,5,6}
            if not any(l in planted for l in c):c[0]=-c[0]
            rows.append(c)
    order=list(range(1,n+1));rng.shuffle(order);signs=[rng.choice([-1,1]) for _ in order]
    rows=[[(1 if l>0 else -1)*order[abs(l)-1]*signs[abs(l)-1] for l in c] for c in rows]
    rng.shuffle(rows)
    return n,rows

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];captures=0;multi=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache']
        for i in range(24):
            n,cs=case(i);sat=truth(n,cs);assert sat==(i>=12)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            baseline=None
            for name,flags in [('baseline',[]),('zero',['--experimental-checkpoint-walk','--walk-start-conflicts','4','--walk-budget','0']),('candidate',['--experimental-checkpoint-walk','--walk-start-conflicts','4','--walk-budget','80000'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],10,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name=='zero':
                    assert traj==baseline and s['walk_checkpoint_captures']==s['walk_work']==s['walk_attempts']==0
                if name=='candidate':
                    assert s['walk_work']<=80000 and s['walk_attempts']<=1 and s['walk_portfolio_lanes']<=3
                    if not sat:
                        assert s['walk_found']==0 and traj==baseline and s['walk_attempts']==1
                        assert s['walk_checkpoint_captures']>=1
                    if s['walk_found']:assert sat and s['walk_best_unsat']==0
                    captures+=s['walk_checkpoint_captures'];multi+=int(s['walk_portfolio_lanes']>=2)
                row={'case':i,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'captures':s['walk_checkpoint_captures'],'lanes':s['walk_portfolio_lanes'],'winner':s['walk_portfolio_winner'],'work':s['walk_work']}
                rows.append(row);print('CHECKPOINT_WALK_RESULT '+json.dumps(row),flush=True)
    assert len(rows)==72 and captures>0 and multi>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'captures':captures,'multi_lane':multi},indent=2)+'\n')
if __name__=='__main__':main()
