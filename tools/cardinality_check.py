#!/usr/bin/env python3
"""Independent original-CNF checks for sparse Hall and aligned clique proofs."""
import argparse,itertools,json,random,tempfile
from pathlib import Path
import benchmark
from parity_check import truth
from proof_formats import verify_native_unsat
from cake_lpr_audit import check as cake_check

def rename(n,cs,seed):
    rng=random.Random(seed);p=list(range(1,n+1));rng.shuffle(p)
    signed=[x if rng.randrange(2) else -x for x in p]
    out=[[signed[abs(l)-1]*(1 if l>0 else -1) for l in c] for c in cs]
    for c in out:rng.shuffle(c)
    rng.shuffle(out)
    return n,out

def php(h,odd,seed):
    m=h+int(odd)
    rows=[[i*h+j+1 for j in range(h)] for i in range(m)]
    cs=rows[:]+[[-rows[i][j],-rows[k][j]] for j in range(h) for i,k in itertools.combinations(range(m),2)]
    return rename(m*h,cs,seed)

def hall(odd,seed):
    edges=[(i,j) for i in range(4) for j in range(3)]+[(i,j) for i in range(4,6) for j in range(3,6)]+[(4,2)]
    if not odd:edges.append((3,3))
    cs=[]
    for side in (0,1):
        for v in range(6):
            row=[i+1 for i,e in enumerate(edges) if e[side]==v]
            cs.append(row)
            cs.extend([[-a,-b] for a,b in itertools.combinations(row,2)])
    return rename(len(edges),cs,seed)

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','lrat-check','cake','output'):
        p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];certified=0;fallback=0;kinds={1:0,2:0}
    cases=[]
    for i in range(24):
        odd=i%2==0;kind=(i//2)%2
        n,cs=hall(odd,78100+i) if kind==0 else php(3+(i%3),odd,78200+i)
        if i%5==0:cs.append(cs[0][:])
        cases.append((n,cs,'UNSAT' if odd else 'SAT',1+kind if odd else 0))
    for i in range(8):
        if i%4==0:
            n,cs=php(3,True,99000+i)
            # One missing cross-row exclusion permits sharing one hole.
            cs.pop(next(k for k,c in enumerate(cs) if len(c)==2))
        else:
            n,cs=php(3,False,99000+i)
            if i%4==1:cs.append([1,-1])
            elif i%4==2:cs.append([1,1,-1])
            else:cs.append(cs[0][:])
        assert truth(n,cs)
        cases.append((n,cs,'SAT',0))
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(n,cs,expected,kind) in enumerate(cases):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            identity=None
            for name,flags in [('control',[]),('cardinality',['--experimental-parity-cardinality']),('zero',['--experimental-parity-cardinality','--parity-budget','0']),('plain_zero',['--parity-budget','0'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--experimental-fast-core','--experimental-literal-cache','--experimental-parity-lrat','--experimental-parity-or-collapse',*flags],60,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(20 if expected=='UNSAT' else 10) and benchmark.classify(r['stdout'])==expected,r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['parity_work']<=100000000
                if expected=='UNSAT':
                    ok,d=verify_native_unsat(a.drat_trim.resolve(),a.lrat_check.resolve(),cnf,proof,300,s,True)
                    assert ok,d
                    if name=='cardinality' and kind:
                        assert s['proof_format']=='lrat' and s['cardinality_kind']==kind and s['cardinality_rows']==s['cardinality_columns']+1 and s['parity_refuted']==1,s
                        ok,d=cake_check(a,cnf,proof);assert ok,d
                        certified+=1;kinds[kind]+=1
                else:
                    ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root);assert ok,d
                    assert s['parity_refuted']==0 and s['proof_format']=='drat'
                    if name=='cardinality':fallback+=1
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='zero':identity=traj;assert s['parity_work']==0
                elif name=='plain_zero':assert identity==traj and s['parity_work']==0
                row={'case':i,'arm':name,'truth':expected,'verified':True,'kind':s['cardinality_kind'],'rows':s['cardinality_rows'],'columns':s['cardinality_columns'],'format':s['proof_format'],'seconds':r['elapsed']}
                rows.append(row);print('CARDINALITY_RESULT '+json.dumps(row),flush=True)
        assert certified==12 and fallback==20 and kinds=={1:6,2:6}
    print(f'PASS: {len(rows)} independently certified cardinality observations; {certified} formally verified composed LRAT proofs; {fallback} original-model fallbacks',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'certified':certified,'fallback':fallback,'kinds':kinds},indent=2)+'\n')
if __name__=='__main__':main()
