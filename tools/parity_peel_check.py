#!/usr/bin/env python3
"""Independent large-system dependency and original-formula proof checks."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from parity_check import xor_row,graph
from proof_formats import verify_native_unsat
from cake_lpr_audit import check as cake_check

def case(seed,kind,odd):
    rng=random.Random(seed)
    n=5010
    cs=xor_row([1,2,3],0)+xor_row([2,3,4],0)+xor_row([1,4],int(odd))
    if kind==0: # one long connected peelable chain
        cs += [c for v in range(5,n+1) for c in xor_row([v-1,v],0)]
    elif kind==1: # independent components, nontrivial residual core
        cs += xor_row([1,2],0)
        cs += [c for v in range(5,n+1) for c in xor_row([v],0)]
    else: # connected residual cycle, no degree-one vertex
        cs += xor_row([1,2],0)
        cs += [c for v in range(5,n+1) for c in xor_row([v-1,v],0)]
        cs += xor_row([1,n],0)
        # Full-component incidence has odd degrees. All-zero assignment
        # satisfies every equation except the intentionally odd charge.
    perm=list(range(1,n+1))
    # Keep the no-leaf core first for one deterministic test; other
    # structures use independently permuted variable IDs.
    if kind!=2:rng.shuffle(perm)
    cs=[[perm[abs(l)-1]*(1 if l>0 else -1) for l in c] for c in cs]
    for c in cs:rng.shuffle(c)
    rng.shuffle(cs)
    return n,cs

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','legacy','drat-trim','lrat-check','cake','output'):
        p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];new_refutations=0;fallbacks=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json';oldproof=root/'old.lrat'
        for i in range(18):
            kind=(i//2)%3;odd=i%2==0;n,cs=case(78100+i,kind,odd)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            oldproof.unlink(missing_ok=True)
            old=benchmark.run_cmd([str(a.legacy.resolve()),str(cnf),str(oldproof),'--locality'],60,4*1024**3)
            assert old['exit_code']==0 and benchmark.classify(old['stdout'])=='UNKNOWN',old
            for name,flags in [('peel',['--experimental-parity-peel']),('zero',['--experimental-parity-peel','--parity-budget','0'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--experimental-parity-lrat','--experimental-fast-core','--experimental-literal-cache',*flags],60,4*1024**3)
                expected='UNSAT' if odd else 'SAT'
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(20 if odd else 10) and benchmark.classify(r['stdout'])==expected,r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
                assert s['parity_work']<=100000000
                if odd:
                    ok,d=verify_native_unsat(a.drat_trim.resolve(),a.lrat_check.resolve(),cnf,proof,300,s,True)
                    assert ok,d
                    if name=='peel':
                        assert s['proof_format']=='lrat' and s['parity_refuted']==1 and s['parity_equations']>4096
                        assert s['parity_residual_components']>=1
                        if kind==0:assert s['parity_peeled_rows']>4096
                        if kind!=0:assert s['parity_elimination_cells']>0
                        ok,d=cake_check(a,cnf,proof);assert ok,d
                        new_refutations+=1
                else:
                    ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    assert ok,d
                    assert s['parity_refuted']==0 and s['proof_format']=='drat'
                    fallbacks+=1
                if name=='zero':assert s['parity_work']==0 and s['proof_format']=='drat'
                row={'case':i,'kind':kind,'arm':name,'truth':expected,'old_algebraic':'UNKNOWN','seconds':r['elapsed'],'format':s['proof_format'],'rows':s['parity_equations'],'peeled':s['parity_peeled_rows'],'components':s['parity_residual_components'],'cells':s['parity_elimination_cells'],'verified':True}
                rows.append(row);print('PEEL_RESULT '+json.dumps(row),flush=True)
        assert new_refutations==9 and fallbacks==18
    print(f'PASS: {len(rows)} independently certified large-system observations; {new_refutations} new algebraic refutations replayed by CakeML; {fallbacks} original SAT models',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'new_refutations':new_refutations},indent=2)+'\n')
if __name__=='__main__':main()
