#!/usr/bin/env python3
"""Prove activation and disabled identity of the optional decision-gap scheduler."""
import argparse,json,tempfile
from pathlib import Path
import benchmark

def pigeon(p):
    h=p-1;v=lambda i,j:1+i*h+j
    rows=[[v(i,j) for j in range(h)] for i in range(p)]
    rows.extend([-v(i,j),-v(k,j)] for j in range(h) for i in range(p) for k in range(i+1,p))
    return p*h,rows

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args()
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        n,cs=pigeon(7)
        cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache','--experimental-specialized-hotpath']
        def execute(flags):
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],30,4*1024**3)
            assert not r['timed_out'] and not r['crashed'] and r['exit_code']==20,r
            s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
            ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,30);assert ok,d
            return s,(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts','walk_work','walk_attempts')))
        gap='--x-walk-decision-gap'
        on=['--experimental-x-cooperate','--walk-start-conflicts','0','--walk-budget','80000']
        a0,x=execute([]);a1,y=execute([gap,'1']);assert x==y and a1['x_decision_triggers']==0
        b0,x=execute(on);b1,y=execute(on+[gap,'0']);assert x==y and b1['x_decision_triggers']==0
        c,_=execute(on+[gap,'1']);assert c['x_decision_triggers']>0 and c['walk_work']<=80000 and c['walk_attempts']<=8,c
        a.output.write_text(json.dumps({'status':'PASS','baseline':b0,'activated':c,'checked':5},indent=2)+'\n')
        print('PASS decision schedule: five independently verified UNSAT executions; triggered',c['x_decision_triggers'])
if __name__=='__main__':main()
