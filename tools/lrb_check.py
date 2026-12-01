#!/usr/bin/env python3
"""Independent LRB truth/model/DRAT and deterministic replay certification."""
import argparse,itertools,json,random,subprocess,tempfile
from pathlib import Path
import benchmark

def truth(n,cs):
    return any(all(any((l>0)==bits[abs(l)-1] for l in c) for c in cs)
               for bits in itertools.product((False,True),repeat=n))
def php(p,h):
    cs=[[i*h+j+1 for j in range(h)] for i in range(p)]
    cs += [[-(i*h+j+1),-(k*h+j+1)] for j in range(h) for i in range(p) for k in range(i+1,p)]
    return p*h,cs,'UNSAT'
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--binary',type=Path,required=True)
    p.add_argument('--drat-trim',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    binary=a.binary.resolve()
    checker=Path(__file__).resolve().parent/'check_model.py'
    rng=random.Random(58291)
    cases=[]
    for i in range(120):
        n=rng.randint(3,8)
        cs=[]
        for _ in range(rng.randint(3,35)):
            c=rng.sample(range(1,n+1),rng.randint(1,min(n,4)))
            cs.append([v*rng.choice((-1,1)) for v in c])
        if i%7==0: cs.append([])
        if i%5==0: cs.extend([[1,-1],[2,2]])
        cases.append((n,cs,'SAT' if truth(n,cs) else 'UNSAT'))
    cases += [php(5,4),php(6,5),php(7,6)]
    records=[];trained=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for i,(n,cs,expected) in enumerate(cases):
            cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            common=['--experimental-fast-core','--experimental-literal-cache','--seed','1']
            identity=None
            for name,extra in [('control',[]),('lrb',['--experimental-lrb']),('lrb-replay',['--experimental-lrb'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                proc=subprocess.run([str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*extra],
                                    capture_output=True,text=True,timeout=60)
                observed=benchmark.classify(proc.stdout)
                if observed!=expected or proc.returncode!=(10 if expected=='SAT' else 20):
                    raise RuntimeError(f'{i}/{name}: expected {expected}, observed {observed}: {proc.stderr}')
                counts=json.loads(stats.read_text())
                if name=='control':
                    assert counts['lrb_rewards']==counts['lrb_participations']==counts['lrb_decisions']==0
                else:
                    assert counts['lrb_decisions']==counts['decisions']
                    if counts['lrb_rewards']>0: trained+=1
                if expected=='SAT':ok,detail=benchmark.verify_sat(checker,cnf,proc.stdout,root)
                else:ok,detail=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
                if not ok:raise RuntimeError(f'{i}/{name}: independent verifier {detail}')
                current=(proc.stdout,proof.read_bytes(),tuple(counts[k] for k in ('conflicts','decisions','propagations','restarts','lrb_rewards','lrb_participations')))
                if name=='lrb':identity=current
                elif name=='lrb-replay' and identity!=current:raise RuntimeError('LRB deterministic replay drift')
                records.append({'case':i,'arm':name,'truth':expected,'verified':True,'rewards':counts['lrb_rewards']})
    assert trained>=6
    report={'status':'PASS','certified_observations':len(records),'trained_observations':trained,'observations':records}
    a.output.write_text(json.dumps(report,indent=2)+'\n')
    print(f'PASS: {len(records)} independently certified LRB observations; {trained} trained',flush=True)
if __name__=='__main__':main()
