#!/usr/bin/env python3
"""Independent models, proofs and exact zero-budget behavior for native hybrid."""
import argparse,itertools,json,random,tempfile
from pathlib import Path
import benchmark
from parity_check import graph,xor_row,truth
from proof_formats import verify_native_unsat

def php(p,h):
    cs=[[i*h+j+1 for j in range(h)] for i in range(p)]
    for j in range(h):
        cs.extend([-(i*h+j+1),-(k*h+j+1)] for i in range(p) for k in range(i+1,p))
    return p*h,cs

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--binary',type=Path,required=True);p.add_argument('--drat-trim',type=Path,required=True)
    p.add_argument('--lrat-check',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();rng=random.Random(920361)
    drat=a.drat_trim.resolve();lrat=a.lrat_check.resolve()
    rows=[];removed=0;algebraic=0;fallback=0
    cases=[]
    for i in range(80):
        if i%4==0:n,cs=graph(6,1,i)
        elif i%4==1:n,cs=graph(6,0,i)
        elif i%4==2:
            n=6;cs=xor_row([1,2,3],0)+xor_row([2,3,4],0)+xor_row([1,4],1)+xor_row([4,5,6],0)
        else:
            n=6;cs=[[v*rng.choice((-1,1)) for v in rng.sample(range(1,n+1),rng.randint(1,4))] for _ in range(12)]
        if i%5==0:cs.append(cs[0][:])
        if i%7==0:cs.append([1,-1])
        rng.shuffle(cs);cases.append((n,cs,'SAT' if truth(n,cs) else 'UNSAT'))
    for i in range(100):
        n=8;cs=[[v*rng.choice((-1,1)) for v in rng.sample(range(1,n+1),3)] for _ in range(20+i%25)]
        cases.append((n,cs,'SAT' if truth(n,cs) else 'UNSAT'))
    for h in range(3,7):
        n,cs=php(h+1,h);cases.append((n,cs,'UNSAT'))
    arms=[('control',[]),('deep',['--experimental-deep-minimize']),('parity',['--experimental-parity-lrat']),('hybrid',['--experimental-parity-lrat','--experimental-deep-minimize']),('zero',['--experimental-parity-lrat','--parity-budget','0','--experimental-deep-minimize','--deep-minimize-budget','0'])]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(n,cs,expected) in enumerate(cases):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            identity=None
            for name,extra in arms:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                cmd=[str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--experimental-fast-core','--experimental-literal-cache',*extra]
                r=benchmark.run_cmd(cmd,30,4*1024**3)
                assert not r['timed_out'] and benchmark.classify(r['stdout'])==expected and r['exit_code']==(10 if expected=='SAT' else 20),r
                s=json.loads(stats.read_text())
                assert s['proof_bytes']==proof.stat().st_size
                assert s['deep_minimize_work']<=2048*s['conflicts']
                if expected=='SAT':
                    ok,detail=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    assert s['proof_format']=='drat'
                else:
                    ok,detail=verify_native_unsat(drat,lrat,cnf,proof,300,s,'--experimental-parity-lrat' in extra)
                    if s['proof_format']=='lrat':algebraic+=1
                    elif name in ('parity','hybrid'):fallback+=1
                assert ok,detail
                trajectory=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='control':identity=trajectory
                elif name=='zero':
                    assert trajectory==identity and s['deep_minimize_work']==0 and s['parity_work']==0
                removed+=s['deep_minimize_removed']
                rows.append({'case':i,'arm':name,'truth':expected,'verified':True,'format':s['proof_format'],'deep_removed':s['deep_minimize_removed']})
        # Test format spoofing and checker rejection on a real hinted proof.
        n,cs=graph(8,1,73);cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
        r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--experimental-parity-lrat'],30,4*1024**3)
        assert r['exit_code']==20
        s=json.loads(stats.read_text());assert s['proof_format']=='lrat'
        assert verify_native_unsat(drat,lrat,cnf,proof,300,s,True)[0]
        assert not verify_native_unsat(drat,lrat,cnf,proof,300,s,False)[0]
        assert not verify_native_unsat(drat,lrat,cnf,proof,300,{**s,'proof_format':'drat'},True)[0]
        lines=proof.read_bytes().splitlines();proof.write_bytes(b'\n'.join(lines[:-1])+b'\n')
        s['proof_bytes']=proof.stat().st_size
        assert not verify_native_unsat(drat,lrat,cnf,proof,300,s,True)[0]
    assert removed>0 and algebraic>=80 and fallback>0
    print(f'PASS: {len(rows)} independently certified hybrid observations; {algebraic} LRAT refutations; {fallback} DRAT fallbacks; {removed} recursively removed literals; format spoof/truncation rejected',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','observations':rows,'lrat':algebraic,'drat_fallback':fallback,'removed':removed},indent=2)+'\n')
if __name__=='__main__':main()
