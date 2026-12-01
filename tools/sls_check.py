#!/usr/bin/env python3
"""Independent SAT-only search certification, failed-search CDCL identity."""
import argparse,itertools,json,random,subprocess,tempfile
from pathlib import Path
import benchmark

def truth(n,cs):
    return any(all(any((l>0)==bits[abs(l)-1] for l in c) for c in cs)
               for bits in itertools.product((False,True),repeat=n))

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--binary',type=Path,required=True)
    p.add_argument('--drat-trim',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    binary=a.binary.resolve()
    checker=Path(__file__).resolve().parent/'check_model.py'
    rng=random.Random(310451)
    records=[];witnesses=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for i in range(120):
            n=rng.randint(3,8)
            clauses=[]
            for _ in range(rng.randint(1,30)):
                clause=rng.sample(range(1,n+1),rng.randint(1,min(n,4)))
                clauses.append([v*rng.choice((-1,1)) for v in clause])
            if i%5==0: clauses += [[1,-1],[2,2]]
            if i%9==0: clauses += [[]]
            expected='SAT' if truth(n,clauses) else 'UNSAT'
            cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
            cnf.write_text(f'p cnf {n} {len(clauses)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in clauses))
            common=['--experimental-fast-core','--experimental-literal-cache']
            arms=[('control',[]),('sls',['--experimental-sls','--sls-budget','20000']),
                  ('zero-budget',['--experimental-sls','--sls-budget','0'])]
            identity=None
            for name,extra in arms:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                proc=subprocess.run([str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*extra],
                                    capture_output=True,text=True,timeout=30)
                observed=benchmark.classify(proc.stdout)
                if observed!=expected or proc.returncode!=(10 if expected=='SAT' else 20):
                    raise RuntimeError(f'{i}/{name}: expected {expected}, observed {observed}: {proc.stderr}')
                counts=json.loads(stats.read_text())
                assert counts['sls_work']<=20000 and counts['sls_attempts']<=4
                if name!='sls': assert counts['sls_work']==counts['sls_found']==0
                if counts['sls_found']: assert expected=='SAT';witnesses+=1
                if expected=='SAT': ok,detail=benchmark.verify_sat(checker,cnf,proc.stdout,root)
                else: ok,detail=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
                if not ok: raise RuntimeError(f'{i}/{name}: independent verification failed {detail}')
                current=(proc.stdout,proof.read_bytes(),tuple(counts[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='control': identity=current
                elif not counts['sls_found'] and current!=identity:
                    raise RuntimeError(f'{i}/{name}: failed search altered deterministic CDCL identity')
                records.append({'case':i,'arm':name,'truth':expected,'verified':True,'sls_found':counts['sls_found']})
    assert witnesses>0
    report={'status':'PASS','certified_observations':len(records),'native_witnesses':witnesses,'observations':records}
    a.output.write_text(json.dumps(report,indent=2)+'\n')
    print(f'PASS: {len(records)} independently certified stochastic-search observations; {witnesses} direct SAT witnesses',flush=True)
if __name__=='__main__': main()
