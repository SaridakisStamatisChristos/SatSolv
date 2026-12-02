#!/usr/bin/env python3
"""Independent original-CNF truth, proof and zero-budget checks for v15."""
import argparse,itertools,json,tempfile
from pathlib import Path
import benchmark
from cardinality_check import rename
from parity_check import truth
from proof_formats import verify_native_unsat
from cake_lpr_audit import check as cake_check

def fixture(positive,seed,variant):
    # Four obligations, three capacity-one columns; no column ALO.
    # Row widths are deliberately irregular. The first is a unit.
    rows=[[1],[2,3],[4,5,6],[7,8,9]]
    cols=[[1,2,4,7],[3,5,8],[6,9]]
    cs=[r[:] for r in rows]+[[-2,-3]]
    cs.extend([[-x,-y] for col in cols for x,y in itertools.combinations(col,2)
               if positive or {x,y}!={6,9}])
    if variant%3==0:cs.append(rows[2][:])
    if variant%3==1:cs.append([1,-1])
    if variant%3==2:cs.append([2,2,-2])
    return rename(9,cs,seed)

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','lrat-check','cake','output'):
        p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];certified=0;fallback=0
    common=['--experimental-fast-core','--experimental-literal-cache',
            '--experimental-parity-lrat','--experimental-parity-or-collapse',
            '--experimental-parity-cardinality']
    extra=['--experimental-parity-sparse-hall']
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i in range(32):
            positive=i<12
            n,cs=fixture(positive,15100+i,i)
            assert truth(n,cs)==(not positive)
            expected='UNSAT' if positive else 'SAT'
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            identity=None
            for name,flags in [('control',[]),('candidate',extra),
                               ('zero',extra+['--parity-budget','0']),('plain_zero',['--parity-budget','0'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),
                    '--stats-json',str(stats),*common,*flags],60,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(20 if positive else 10),r
                assert benchmark.classify(r['stdout'])==expected,r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
                assert s['parity_work']<=100000000
                if positive:
                    ok,d=verify_native_unsat(a.drat_trim.resolve(),a.lrat_check.resolve(),cnf,proof,300,s,True)
                    assert ok,d
                    if name=='candidate':
                        assert s['cardinality_kind']==3 and s['cardinality_rows']==s['cardinality_columns']+1 and s['proof_format']=='lrat' and s['parity_refuted']==1,s
                        ok,d=cake_check(a,cnf,proof);assert ok,d
                        certified+=1
                else:
                    ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    assert ok,d
                    assert s['parity_refuted']==0 and s['proof_format']=='drat'
                    if name=='candidate':fallback+=1
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='zero':identity=traj;assert s['parity_work']==0
                elif name=='plain_zero':assert identity==traj and s['parity_work']==0
                row={'case':i,'arm':name,'truth':expected,'verified':True,'kind':s['cardinality_kind'],
                     'rows':s['cardinality_rows'],'columns':s['cardinality_columns'],'format':s['proof_format']}
                rows.append(row);print('SPARSE_HALL_RESULT '+json.dumps(row),flush=True)
        assert certified==12 and fallback==20
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'certified':certified,'fallback':fallback},indent=2)+'\n')
if __name__=='__main__':main()
