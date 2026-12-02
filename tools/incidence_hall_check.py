#!/usr/bin/env python3
"""Native original-CNF verification of graph-incidence Hall candidates."""
import argparse,itertools,json,tempfile
from pathlib import Path
import benchmark
from cardinality_check import rename
from parity_check import truth
from proof_formats import verify_native_unsat
from cake_lpr_audit import check as cake_check

RAW=[[-4,-6],[-3,-11],[-10,-12],[-7,-10],[-1,-12],[7,8,9],[-3,-8],[-5,-6],[-10,-11],[4,5,6],[-8,-11],[9],[-1,-7],[-1,-10],[12],[2,5],[-2,-5],[-6,-11],[-1,-2],[-1,-4],[-6,-8],[-8,-9],[-3,-6],[-2,-3],[-7,-12],[-7,-9],[-4,-10],[1,2,3],[-4,-7],[3,6,8,11],[10,11],[1,4,7,10,12],[-4,-12],[-4,-5],[-7,-8],[-1,-3]]
def fixture(positive,i):
    if positive:
        return (12,[c[:] for c in RAW]) if i==0 else rename(12,RAW,16100+i)
    # A balanced graph with a perfect matching; also exercise isolated units.
    left=[[1,2,3],[4,5,6],[7,8,9],[10,11],[12,13]]
    right=[[1,4,7,10,12],[2,5],[3,6,8,11],[9],[13]]
    cs=[c[:] for c in left+right]
    cs.extend([-x,-y] for c in left+right for x,y in itertools.combinations(c,2))
    if i%2==0:cs.append([1,-1])
    return rename(13,cs,16200+i)

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','lrat-check','cake','output'):
        p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];native=0;fallback=0
    common=['--experimental-fast-core','--experimental-literal-cache','--experimental-parity-lrat',
            '--experimental-parity-or-collapse','--experimental-parity-cardinality','--experimental-parity-sparse-hall']
    extra=['--experimental-parity-incidence-hall']
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i in range(24):
            positive=i<12;n,cs=fixture(positive,i)
            assert truth(n,cs)==(not positive)
            expected='UNSAT' if positive else 'SAT'
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            identity=None
            for name,flags in [('candidate',extra),('zero',extra+['--parity-budget','0']),('plain_zero',['--parity-budget','0'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],60,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(20 if positive else 10),r
                assert benchmark.classify(r['stdout'])==expected
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['parity_work']<=100000000
                if positive:
                    ok,d=verify_native_unsat(a.drat_trim.resolve(),a.lrat_check.resolve(),cnf,proof,300,s,True)
                    assert ok,d
                    if name=='candidate' and s['cardinality_kind']==4:
                        assert s['proof_format']=='lrat' and s['parity_refuted']==1 and s['cardinality_rows']==s['cardinality_columns']+1
                        ok,d=cake_check(a,cnf,proof);assert ok,d
                        native+=1
                    if i==0 and name=='candidate':assert s['cardinality_kind']==4,s
                else:
                    ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    assert ok,d
                    assert s['parity_refuted']==0 and s['proof_format']=='drat'
                    if name=='candidate':fallback+=1
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='zero':identity=traj;assert s['parity_work']==0
                elif name=='plain_zero':assert identity==traj and s['parity_work']==0
                row={'case':i,'arm':name,'truth':expected,'verified':True,'kind':s['cardinality_kind'],'format':s['proof_format']}
                rows.append(row);print('INCIDENCE_HALL_RESULT '+json.dumps(row),flush=True)
        assert native>=1 and fallback==12
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'native_incidence_proofs':native,'sat_fallbacks':fallback},indent=2)+'\n')
if __name__=='__main__':main()
