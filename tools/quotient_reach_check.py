#!/usr/bin/env python3
"""Check structural route, full original models, external proofs, and disabled identity."""
import argparse,json,tempfile
from pathlib import Path
import benchmark
from reach_minimize_check import fixture
from exhaustive_check import truth

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common=['--experimental-fast-core','--experimental-literal-cache']
        for i in range(16):
            n,cs=fixture(i if i<8 else i+16);sat=truth(n,cs);assert sat==(i<8)
            for compressed in (False,True):
                # Signed equivalence classes preserve all original solutions.
                # 12 aliases for 8 core variables guarantee a majority quotient.
                nn=n+12 if compressed else n
                formula=list(cs)
                if compressed:
                    for v in range(n+1,nn+1):
                        l=1 if v%2 else -1
                        formula.extend([[-v,l],[v,-l]])
                cnf.write_text(f'p cnf {nn} {len(formula)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in formula))
                baseline=None
                for name,flags in [('baseline',[]),('candidate',['--experimental-quotient-reach','--reach-minimize-start','0'])]:
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*([] if compressed else ['--no-congruence']),*flags],10,4*1024**3)
                    assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                    s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
                    if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                    assert ok,d
                    traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                    if name=='baseline':baseline=traj
                    else:
                        assert s['quotient_reach_enabled']==int(compressed),s
                        if compressed:assert s['quotient_reach_removed_variables']>=12
                        else:assert traj==baseline and s['reach_minimize_work']==s['reach_minimize_removed']==0
                        assert s['reach_minimize_work']<=96*s['conflicts']
                    row={'case':i,'compressed':compressed,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'enabled':s['quotient_reach_enabled'],'removed':s['reach_minimize_removed']}
                    rows.append(row);print('QUOTIENT_REACH_RESULT '+json.dumps(row),flush=True)
    assert len(rows)==64 and sum(r['enabled'] for r in rows)==16
    a.output.write_text(json.dumps({'status':'PASS','rows':rows},indent=2)+'\n')
if __name__=='__main__':main()
