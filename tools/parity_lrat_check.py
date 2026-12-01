#!/usr/bin/env python3
"""Independent hinted LRAT export qualification, supplementary to DRAT."""
import argparse,json,random,tempfile,time,hashlib
from pathlib import Path
import benchmark
from parity_check import graph,xor_row

def run(a,cnf,proof,expected=True):
    proof.unlink(missing_ok=True)
    rec=benchmark.run_cmd([str(a.exporter.resolve()),str(cnf),str(proof),*(['--sliced'] if a.sliced else (['--locality'] if a.locality else []))],60,4*1024**3)
    result='TIMEOUT' if rec['timed_out'] else benchmark.classify(rec['stdout'])
    if not expected:
        assert result=='UNKNOWN' and rec['exit_code']==0 and not proof.exists(),rec
        return {'result':result,'seconds':rec['elapsed']}
    assert result=='UNSAT' and rec['exit_code']==20 and proof.exists(),rec
    data=next(json.loads(x.split('PARITY_LRAT ',1)[1]) for x in rec['stdout'].splitlines() if 'PARITY_LRAT ' in x)
    checked=benchmark.run_cmd([str(a.checker.resolve()),str(cnf),str(proof)],300,4*1024**3)
    report={'result':result,'seconds':rec['elapsed'],'verification_seconds':checked['elapsed'],'proof_bytes':proof.stat().st_size,**data}
    print('LRAT_RESULT '+json.dumps(report),flush=True)
    assert not checked['timed_out'] and checked['exit_code']==0 and 'c VERIFIED' in checked['stdout'].splitlines(),checked
    return report

def write(cnf,n,cs):
    cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--exporter',type=Path,required=True);p.add_argument('--checker',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True);p.add_argument('--scale',type=int,default=0)
    p.add_argument('--cnf',type=Path);p.add_argument('--sha256')
    p.add_argument('--locality',action='store_true')
    p.add_argument('--sliced',action='store_true')
    a=p.parse_args();reports=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.lrat'
        if a.cnf:
            assert a.sha256 and hashlib.sha256(a.cnf.read_bytes()).hexdigest()==a.sha256
            reports.append(run(a,a.cnf.resolve(),proof))
        elif a.scale:
            n,cs=graph(a.scale,1,29118);write(cnf,n,cs);reports.append(run(a,cnf,proof))
        else:
            rng=random.Random(92187)
            for i in range(30):
                n,cs=graph(6+2*(i%3),1,i)
                if i%5==0:cs.append(cs[0][:])
                if i%7==0:cs.append([1,-1])
                for c in cs:rng.shuffle(c)
                rng.shuffle(cs);write(cnf,n,cs);reports.append(run(a,cnf,proof))
            for i in range(10):
                n=6;cs=xor_row([1,2,3],0)+xor_row([2,3,4],0)+xor_row([1,4],1)+xor_row([4,5,6],0)
                rng.shuffle(cs);write(cnf,n,cs);reports.append(run(a,cnf,proof))
            for i in range(10):
                n,cs=graph(6,0,i);write(cnf,n,cs);reports.append(run(a,cnf,proof,False))
            # Adversarial verifier check: remove the final empty clause.
            n,cs=graph(8,1,99);write(cnf,n,cs);run(a,cnf,proof)
            lines=proof.read_text().splitlines();proof.write_text('\n'.join(lines[:-1])+'\n')
            bad=benchmark.run_cmd([str(a.checker.resolve()),str(cnf),str(proof)],30,4*1024**3)
            assert bad['exit_code']!=0 and 'c VERIFIED' not in bad['stdout'].splitlines()
            print('PASS: 40 explicit LRAT refutations, 10 UNKNOWN fallbacks, truncated proof rejected',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','observations':reports},indent=2)+'\n')
if __name__=='__main__':main()
