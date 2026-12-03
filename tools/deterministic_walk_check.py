#!/usr/bin/env python3
"""Certify a fixed conflict rescue checkpoint independent of the wall-clock trigger."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def fixture(i):
    rng=random.Random(25000+i);n=6
    if i<12:
        cs=[[v if mask&(1<<(v-1)) else -v for v in range(1,n+1)] for mask in range(1<<n)]
    else:
        planted={1,-2,3,4,5,6}
        cs=[[-1,-2],[1,2],[3,4],[5,6]]
        for _ in range(18):
            c=[v if rng.randrange(2) else -v for v in rng.sample(range(1,n+1),3)]
            if not any(l in planted for l in c):c[0]=-c[0]
            cs.append(c)
    order=list(range(1,n+1));rng.shuffle(order);signs=[rng.choice([-1,1]) for _ in order]
    cs=[[(1 if l>0 else -1)*order[abs(l)-1]*signs[abs(l)-1] for l in c] for c in cs]
    rng.shuffle(cs);return n,cs

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];triggered=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache']
        for i in range(24):
            n,cs=fixture(i);sat=truth(n,cs);assert sat==(i>=12)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            target=0 if sat else 4
            active=['--experimental-deterministic-walk','--walk-start-conflicts',str(target),'--walk-budget','80000']
            baseline=None;observed=None
            for name,flags in [('baseline',[]),('zero',active[:-1]+['0']),('deferred',['--experimental-deterministic-walk','--walk-start-conflicts','1000000']),('first',active+['--time-limit','10']),('second',active+['--time-limit','20'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],25,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name in ('zero','deferred'):
                    assert traj==baseline and s['walk_attempts']==s['walk_trigger_kind']==s['walk_work']==0
                if name in ('first','second'):
                    assert s['walk_attempts']==1 and s['walk_trigger_kind']==1 and s['walk_trigger_conflicts']==target
                    assert s['walk_work']<=80000
                    if not sat:assert not s['walk_found'] and traj==baseline
                    if s['walk_found']:assert sat and s['walk_best_unsat']==0
                    fingerprint=(traj,tuple(s[k] for k in ('walk_phase_hash','walk_trigger_conflicts','walk_work','walk_flips','walk_initial_unsat','walk_best_unsat','walk_found')))
                    if name=='first':observed=fingerprint
                    else:assert observed==fingerprint
                    triggered+=1
                row={'case':i,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'trigger':s['walk_trigger_kind'],'conflicts':s['walk_trigger_conflicts'],'phase_hash':s['walk_phase_hash'],'work':s['walk_work']}
                rows.append(row);print('DETERMINISTIC_WALK_RESULT '+json.dumps(row),flush=True)
    assert len(rows)==120 and triggered==48
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'triggered':triggered},indent=2)+'\n')
if __name__=='__main__':main()
