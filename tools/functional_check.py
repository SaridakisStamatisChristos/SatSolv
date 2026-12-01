#!/usr/bin/env python3
"""Independent functional-cut certification on truth-table circuit equivalences."""
import argparse,itertools,json,random,tempfile
from pathlib import Path
import benchmark

def gate(out,inputs,fn):
    return [[-v if b else v for v,b in zip(inputs,bits)]+[out if fn(*bits) else -out]
            for bits in itertools.product((False,True),repeat=len(inputs))]
def formula(case,rng):
    # Three-input associative XOR or AND, implemented in two different orders.
    x=case%2
    op=(lambda a,b:a!=b) if x else (lambda a,b:a and b)
    cs=gate(4,[1,2],op)+gate(5,[4,3],op)+gate(6,[2,3],op)+gate(7,[1,6],op)
    if case%3==0:cs += [[5,7],[-5,-7]]
    if case%5==0:cs += [[1,-1],cs[0][:]]
    # Permute both variable labels and literal signs, preserving exact logic.
    perm=list(range(1,8));rng.shuffle(perm)
    signs=[rng.choice((-1,1)) for _ in perm]
    cs=[[perm[abs(l)-1]*signs[abs(l)-1]*(1 if l>0 else -1) for l in c] for c in cs]
    rng.shuffle(cs)
    truth=any(all(any((l>0)==bits[abs(l)-1] for l in c) for c in cs) for bits in itertools.product((False,True),repeat=7))
    return cs,'SAT' if truth else 'UNSAT'
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--binary',type=Path,required=True);p.add_argument('--drat-trim',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();rng=random.Random(92187);rows=[];gains=0;compositions=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        for i in range(90):
            cs,expected=formula(i,rng)
            cnf.write_text(f'p cnf 7 {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            identity=None
            for name,extra in [('control',[]),('cuts',['--experimental-functional-cuts']),('cuts-no-congruence',['--experimental-functional-cuts','--no-congruence']),('zero',['--experimental-functional-cuts','--functional-budget','0'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                args=[str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--experimental-fast-core','--experimental-literal-cache',*extra]
                result=benchmark.run_cmd(args,30,4*1024**3)
                assert not result['timed_out'] and benchmark.classify(result['stdout'])==expected,result
                data=json.loads(stats.read_text());assert data['functional_work']<=8000000
                if expected=='SAT':ok,detail=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,result['stdout'],root)
                else:ok,detail=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
                assert ok,detail
                assert data['proof_bytes']==proof.stat().st_size
                trajectory=(result['stdout'],proof.read_bytes(),tuple(data[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='control':identity=trajectory
                elif name=='zero':assert trajectory==identity and data['functional_work']==0
                gains+=data['functional_equivalences'];compositions+=data['functional_compositions']
                rows.append({'case':i,'arm':name,'truth':expected,'verified':True,'equivalences':data['functional_equivalences'],'compositions':data['functional_compositions']})
        assert gains>0 and compositions>0
    print(f'PASS: {len(rows)} independently certified functional-cut observations; {gains} equivalences, {compositions} compositions',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','observations':rows,'equivalences':gains,'compositions':compositions},indent=2)+'\n')
if __name__=='__main__':main()
