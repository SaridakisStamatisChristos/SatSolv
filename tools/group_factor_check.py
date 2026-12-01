#!/usr/bin/env python3
"""Independent group-factor model and DRAT certification, with forced RAT use."""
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
    observations=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for i in range(120):
            signs=[1]+[rng.choice((-1,1)) for _ in range(8)]
            left=[(signs[1],2*signs[2]),(3*signs[3],4*signs[4])]
            right=[(5*signs[5],6*signs[6]),(7*signs[7],8*signs[8])]
            clauses=[x+y for x in left for y in right]
            # Test duplicate clauses, permuted input order and other constraints.
            if i%3==0: clauses.append(clauses[0])
            if i%2: clauses.extend([(9,10),(9,-10),(-9,10),(-9,-10)])
            else: clauses.extend([(9,10),(-9,10)])
            if i%5==0: clauses.extend([(1,-1),(8,8)])
            clauses=[list(c) for c in clauses]
            for c in clauses: rng.shuffle(c)
            rng.shuffle(clauses)
            expected='SAT' if truth(10,clauses) else 'UNSAT'
            cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
            cnf.write_text(f'p cnf 10 {len(clauses)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in clauses))
            common=['--experimental-target-phases','--search-warmup','1000000']
            arms=[('control',[]),('exact',['--experimental-fast-core','--experimental-literal-cache']),
                  ('groups',['--experimental-bva-groups']),
                  ('groups-exact',['--experimental-bva-groups','--experimental-fast-core','--experimental-literal-cache']),
                  ('zero-budget',['--experimental-bva-groups','--bva-budget','0'])]
            identity=None
            for name,extra in arms:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                proc=subprocess.run([str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*extra],
                                    capture_output=True,text=True,timeout=30)
                observed=benchmark.classify(proc.stdout)
                if observed!=expected or proc.returncode!=(10 if expected=='SAT' else 20):
                    raise RuntimeError(f'{i}/{name}: expected {expected}, observed {observed}: {proc.stderr}')
                counts=json.loads(stats.read_text())
                if name in ('groups','groups-exact'):
                    assert counts['bva_variables_added']>=1 and counts['bva_literals_saved']>0
                else: assert counts['bva_variables_added']==0
                assert counts['bva_work']<=2000000
                if expected=='SAT':
                    ok,detail=benchmark.verify_sat(checker,cnf,proc.stdout,root)
                else:
                    ok,detail=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
                if not ok: raise RuntimeError(f'{i}/{name}: independent verification failed {detail}')
                if name in ('control','exact','zero-budget'):
                    current=(proc.stdout,proof.read_bytes(),tuple(counts[k] for k in ('conflicts','decisions','propagations','restarts')))
                    if name=='control': identity=current
                    elif current!=identity: raise RuntimeError(f'{i}/{name}: exact trajectory/proof mismatch')
                observations.append({'case':i,'arm':name,'truth':expected,'verified':True,'extensions':counts['bva_variables_added']})
            if i%20==0: print(f'certified case {i}/120',flush=True)
    report={'status':'PASS','certified_observations':len(observations),'observations':observations}
    a.output.write_text(json.dumps(report,indent=2)+'\n')
    print(f'PASS: {len(observations)} independently certified group-factor observations',flush=True)
if __name__=='__main__': main()
