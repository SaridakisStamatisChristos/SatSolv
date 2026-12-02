#!/usr/bin/env python3
"""Independent verified checker replay of native SatSolv LRAT output."""
import argparse,hashlib,json,random,tempfile
from pathlib import Path
import benchmark
from parity_check import graph,xor_row

def write(cnf,n,cs):
    cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))

def check(a,cnf,proof):
    r=benchmark.run_cmd([str(a.cake.resolve()),'--CML_HEAP_SIZE=2048','--CML_STACK_SIZE=512',str(cnf),str(proof)],300,4*1024**3)
    ok=not r['timed_out'] and not r['crashed'] and r['exit_code']==0 and 's VERIFIED UNSAT' in r['stdout'].splitlines()
    return ok,r

def run(a,cnf,root):
    proof=root/'proof.lrat';stats=root/'stats.json'
    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
    cmd=[str(a.binary.resolve()),str(cnf),'--experimental-fast-core','--experimental-literal-cache','--experimental-parity-lrat','--experimental-deep-minimize','--time-limit','60','--seed','1','--proof',str(proof),'--stats-json',str(stats)]
    r=benchmark.run_cmd(cmd,60,4*1024**3)
    assert not r['timed_out'] and not r['crashed'] and r['exit_code']==20 and benchmark.classify(r['stdout'])=='UNSAT',r
    s=json.loads(stats.read_text());assert s['proof_format']=='lrat' and s['parity_refuted']==1 and s['conflicts']==0
    assert s['proof_bytes']==proof.stat().st_size
    ok,verified=check(a,cnf,proof)
    report={'solver_seconds':r['elapsed'],'verification_seconds':verified['elapsed'],'proof_bytes':s['proof_bytes'],'equations':s['parity_equations'],'proof_sha256':benchmark.sha256(proof),'cnf_sha256':benchmark.sha256(cnf),'verified':ok}
    print('CAKE_LPR_RESULT '+json.dumps(report),flush=True)
    assert ok,verified
    return report

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--binary',type=Path,required=True);p.add_argument('--cake',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--cnf',type=Path);p.add_argument('--sha256')
    a=p.parse_args();rows=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.lrat'
        if a.cnf:
            assert a.sha256 and benchmark.sha256(a.cnf)==a.sha256
            rows.append(run(a,a.cnf.resolve(),root))
        else:
            rng=random.Random(92187)
            for i in range(40):
                if i<30:n,cs=graph(6+2*(i%3),1,i)
                else:
                    n=6;cs=xor_row([1,2,3],0)+xor_row([2,3,4],0)+xor_row([1,4],1)+xor_row([4,5,6],0)
                if i%5==0:cs.append(cs[0][:])
                if i%7==0:cs.append([1,-1])
                for c in cs:rng.shuffle(c)
                rng.shuffle(cs);write(cnf,n,cs)
                rows.append(run(a,cnf,root))
            # Deliberately invalidate the final conclusion and bind the same
            # valid proof to a satisfiable formula with matching dimensions.
            n,cs=graph(8,1,73);write(cnf,n,cs);run(a,cnf,root)
            _,sat=graph(8,0,73);other=root/'different.cnf';write(other,n,sat)
            assert not check(a,other,proof)[0], 'checker accepted proof against satisfiable formula'
            lines=proof.read_bytes().splitlines();proof.write_bytes(b'\n'.join(lines[:-1])+b'\n')
            assert not check(a,cnf,proof)[0], 'checker accepted truncated proof'
            print('PASS: 40 native LRAT refutations accepted by verified checker; cross-formula and truncation rejected',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','checker_sha256':benchmark.sha256(a.cake),'solver_sha256':benchmark.sha256(a.binary),'observations':rows},indent=2)+'\n')
if __name__=='__main__':main()
