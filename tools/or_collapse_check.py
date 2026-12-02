#!/usr/bin/env python3
"""Independent original-CNF verification of certified OR-pair abstraction."""
import argparse,itertools,json,random,tempfile
from pathlib import Path
import benchmark
from parity_check import graph,xor_row,truth
from proof_formats import verify_native_unsat
from cake_lpr_audit import check as cake_check

def expand(n,cs,seed):
    # Replace each variable by the OR of two independent variables.
    # Distribute negative OR occurrences over CNF exactly.
    rng=random.Random(seed)
    perm=list(range(1,2*n+1));rng.shuffle(perm)
    out=[]
    for c in cs:
        options=[]
        for l in c:
            a,b=perm[2*(abs(l)-1):2*abs(l)]
            options.append([(a,b)] if l>0 else [(-a,),(-b,)])
        for terms in itertools.product(*options):
            row=[l for t in terms for l in t];rng.shuffle(row);out.append(row)
    rng.shuffle(out)
    return 2*n,out

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','lrat-check','cake','output'):
        p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];certified=0;fallback=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        cases=[]
        for i in range(24):
            odd=i%2==0
            n,cs=graph(4+2*(i%3),int(odd),71200+i)
            n,cs=expand(n,cs,82100+i)
            if i%5==0:cs.append(cs[0][:])
            cases.append((n,cs,'UNSAT' if odd else 'SAT',odd))
        # Non-mirrored negatives and tautological / duplicate-literal
        # input must not create spurious equalities or false refutations.
        for i in range(8):
            n,cs=expand(*graph(4,0,i),93400+i)
            if i%4==0:cs.pop()
            elif i%4==1:cs.append([1,-1])
            elif i%4==2:cs.append([1,1,-1])
            else:cs.append(cs[0][:])
            assert truth(n,cs)
            cases.append((n,cs,'SAT',False))
        for i,(n,cs,expected,force) in enumerate(cases):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            identity=None
            for name,flags in [('control',[]),('collapse',['--experimental-parity-or-collapse']),('zero',['--experimental-parity-or-collapse','--parity-budget','0']),('plain_zero',['--parity-budget','0'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--experimental-fast-core','--experimental-literal-cache','--experimental-parity-lrat',*flags],60,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(20 if expected=='UNSAT' else 10) and benchmark.classify(r['stdout'])==expected,r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['parity_work']<=100000000
                if expected=='UNSAT':
                    ok,d=verify_native_unsat(a.drat_trim.resolve(),a.lrat_check.resolve(),cnf,proof,300,s,True)
                    assert ok,d
                    if name=='collapse' and force:
                        assert s['proof_format']=='lrat' and s['parity_collapsed_pairs']>0 and s['parity_refuted']==1
                        ok,d=cake_check(a,cnf,proof);assert ok,d
                        certified+=1
                else:
                    ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root);assert ok,d
                    assert s['parity_refuted']==0 and s['proof_format']=='drat'
                    if name=='collapse':fallback+=1
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='zero':identity=traj;assert s['parity_work']==0
                elif name=='plain_zero':assert identity==traj and s['parity_work']==0
                rows.append({'case':i,'arm':name,'truth':expected,'verified':True,'pairs':s['parity_collapsed_pairs'],'format':s['proof_format'],'seconds':r['elapsed']})
        assert certified==12 and fallback==20
    print(f'PASS: {len(rows)} independently certified OR-collapse observations; {certified} formally verified composed LRAT proofs; {fallback} original-model fallbacks',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'certified':certified,'fallback':fallback},indent=2)+'\n')
if __name__=='__main__':main()
