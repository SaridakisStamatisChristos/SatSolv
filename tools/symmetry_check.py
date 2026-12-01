#!/usr/bin/env python3
"""Independent original-CNF symmetry proof and model checks."""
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
    records=[];transformed=0;multi=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for i in range(100):
            # Two identical copies of independently generated signed CNFs.
            # Half the cases include a non-unit UNSAT subformula.
            cs=[[-1,2],[-2,3],[-3,4],[-4,2]]
            if i%2: cs += [[1,2],[1,-2],[-1,2],[-1,-2]]
            else: cs += [[1,3]]
            for _ in range(rng.randint(0,5)):
                vs=rng.sample(range(1,5),rng.randint(2,4))
                cs.append([v*rng.choice((-1,1)) for v in vs])
            clauses=cs+[[l+4 if l>0 else l-4 for l in c] for c in cs]
            if i%5==0: clauses += [[1,-1],[5,-5]]
            # Randomly permute labels so discovery cannot rely on adjacency.
            perm=list(range(1,9));rng.shuffle(perm)
            clauses=[[perm[abs(l)-1]*(1 if l>0 else -1) for l in c] for c in clauses]
            rng.shuffle(clauses)
            expected='SAT' if truth(8,clauses) else 'UNSAT'
            cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
            cnf.write_text(f'p cnf 8 {len(clauses)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in clauses))
            common=['--experimental-fast-core','--experimental-literal-cache']
            arms=[('control',[]),('symmetry',['--experimental-symmetry']),
                  ('no-congruence',['--experimental-symmetry','--no-congruence']),
                  ('zero-budget',['--experimental-symmetry','--symmetry-budget','0'])]
            identity=None
            for name,extra in arms:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                proc=subprocess.run([str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*extra],
                                    capture_output=True,text=True,timeout=30)
                observed=benchmark.classify(proc.stdout)
                if observed!=expected or proc.returncode!=(10 if expected=='SAT' else 20):
                    raise RuntimeError(f'{i}/{name}: expected {expected}, observed {observed}: {proc.stderr}')
                counts=json.loads(stats.read_text())
                assert counts['symmetry_work']<=4000000 and counts['symmetry_breaks']<=2
                if name in ('control','zero-budget'): assert counts['symmetry_breaks']==0
                if counts['symmetry_breaks']:
                    transformed+=1
                    if counts['symmetry_moved']>=4:multi+=1
                if expected=='SAT': ok,detail=benchmark.verify_sat(checker,cnf,proc.stdout,root)
                else: ok,detail=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
                if not ok: raise RuntimeError(f'{i}/{name}: independent verification failed {detail}')
                current=(proc.stdout,proof.read_bytes(),tuple(counts[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='control': identity=current
                elif name=='zero-budget' and current!=identity: raise RuntimeError(f'{i}: zero-budget trajectory drift')
                records.append({'case':i,'arm':name,'truth':expected,'verified':True,'breaks':counts['symmetry_breaks'],'moved':counts['symmetry_moved']})
    assert transformed>=100 and multi>=50
    report={'status':'PASS','certified_observations':len(records),'transformed_observations':transformed,'multi_pair_observations':multi,'observations':records}
    a.output.write_text(json.dumps(report,indent=2)+'\n')
    print(f'PASS: {len(records)} independently certified symmetry observations; {transformed} transformed, {multi} multi-pair',flush=True)
if __name__=='__main__':main()
