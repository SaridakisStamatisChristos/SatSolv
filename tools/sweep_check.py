#!/usr/bin/env python3
"""Exercise clausal sweep integration; original-model and independent DRAT checks."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];derived=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--experimental-fast-core','--experimental-literal-cache']
        for i in range(24):
            rng=random.Random(30000+i)
            cs=[[1,2,-3],[1,-2,3],[-1,2,3],[-1,-2,-3],[1,2,-4],[1,-2,4],[-1,2,4],[-1,-2,-4]]
            # Contradiction only through equality of the XOR outputs.
            cs.extend([[3,4],[-3,-4]] if i>=12 else [[3,5],[-4,6]])
            n=6
            # Keep first witness exact, vary signs and clause order thereafter.
            if i:
                signs=[rng.choice([-1,1]) for _ in range(n)]
                cs=[[l*signs[abs(l)-1] for l in c] for c in cs];rng.shuffle(cs)
            sat=truth(n,cs);assert sat==(i<12)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            baseline=None
            for name,flags in [('baseline',[]),('zero',['--experimental-clausal-sweep','--sweep-budget','0']),('candidate',['--experimental-clausal-sweep','--sweep-budget','3000000'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],10,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name=='zero':assert traj==baseline and s['sweep_work']==s['sweep_equivalences']==0
                if name=='candidate':
                    assert s['sweep_work']<=3000000
                    derived+=s['sweep_equivalences']
                rows.append({'case':i,'arm':name,'verified':True,'equivalences':s['sweep_equivalences'],'work':s['sweep_work']})
    assert len(rows)==72 and derived>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'derived':derived},indent=2)+'\n')
if __name__=='__main__':main()
