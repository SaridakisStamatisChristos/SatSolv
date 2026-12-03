#!/usr/bin/env python3
"""Independent LRAT/CakeML proof replay and transactional fallback."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth
from proof_formats import verify_native_unsat
from cake_lpr_audit import check as cake_check

def fixture(i):
    rng=random.Random(24000+i);n=6
    # Complete cube over 3 variables, plus disjoint satisfiable component.
    # Delete one forbidden assignment in the SAT variants.
    cs=[[v if mask&(1<<(v-1)) else -v for v in range(1,4)] for mask in range(8)]
    if i>=16:cs.pop(i%8)
    cs.extend([[4,5],[-5,6],[4,-6],[4,4,-4]])
    order=list(range(1,n+1));rng.shuffle(order);signs=[rng.choice([-1,1]) for _ in order]
    cs=[[(1 if l>0 else -1)*order[abs(l)-1]*signs[abs(l)-1] for l in c] for c in cs]
    rng.shuffle(cs);return n,cs

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','lrat-check','cake','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];certified=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache']
        for i in range(32):
            n,cs=fixture(i);sat=truth(n,cs);assert sat==(i>=16)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            baseline=None
            for name,flags in [('baseline',[]),('zero',['--experimental-structural-resolution','--resolution-budget','0']),('candidate',['--experimental-structural-resolution','--resolution-budget','300000'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],10,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=verify_native_unsat(a.drat_trim.resolve(),a.lrat_check.resolve(),cnf,proof,10,s,True)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name=='zero':assert traj==baseline and s['resolution_work']==s['resolution_refuted']==0
                if name=='candidate':
                    assert s['resolution_work']<=300000
                    if sat:assert traj==baseline and s['resolution_refuted']==0 and s['proof_format']=='drat'
                    else:
                        assert s['resolution_refuted']==1 and s['proof_format']=='lrat' and s['conflicts']==0
                        ok,d=cake_check(a,cnf,proof);assert ok,d
                        certified+=1
                row={'case':i,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'refuted':s['resolution_refuted'],'pivots':s['resolution_pivots'],'work':s['resolution_work']}
                rows.append(row);print('STRUCTURAL_RESOLUTION_RESULT '+json.dumps(row),flush=True)
    assert len(rows)==96 and certified==16
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'certified':certified},indent=2)+'\n')
if __name__=='__main__':main()
