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

def sat_proof_rup(cs,proof,n):
    db=[tuple(sorted(set(c))) for c in cs if not any(-l in c for l in c)]
    data=proof.read_bytes();i=0
    def conflict(c):
        values={}
        def assign(l):
            v=abs(l);s=l>0
            if v in values:return values[v]==s
            values[v]=s;return True
        for l in c:
            if not assign(-l):return True
        changed=True
        while changed:
            changed=False
            for d in db:
                if any(values.get(abs(l))==(l>0) for l in d):continue
                free=[l for l in d if abs(l) not in values]
                if not free:return True
                if len(free)==1:
                    if not assign(free[0]):return True
                    changed=True
        return False
    while i<len(data):
        mode=data[i];i+=1;assert mode in (97,100)
        c=[]
        while data[i]:
            code=0;shift=0
            while True:
                byte=data[i];i+=1;code|=(byte&127)<<shift
                if not byte&128:break
                shift+=7
            lit=-(code>>1) if code&1 else code>>1
            assert 0<abs(lit)<=n;c.append(lit)
        i+=1;c=tuple(sorted(set(c)))
        if mode==97:
            assert conflict(c),('non-RUP SAT proof addition',c,cs)
            db.append(c)
        elif c in db:db.remove(c)

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--binary',type=Path,required=True);p.add_argument('--drat-trim',type=Path,required=True)
    p.add_argument('--lrat-check',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();rng=random.Random(920361)
    drat=a.drat_trim.resolve();lrat=a.lrat_check.resolve()
    rows=[];removed=0;algebraic=0;fallback=0;units=0;equivs=0;paired=0;failed=0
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
    # Explicit paired-consequence fixtures with independently known truth.
    for i in range(24):
        n=6;cs=[[-1,2],[-1,3],[-2,-3,4],[1,5],[1,6],[-5,-6,4 if i%2==0 else -4]]
        if i%3==0:cs.append([-4])
        perm=list(range(1,7));rng.shuffle(perm);signs=[rng.choice((-1,1)) for _ in perm]
        cs=[[perm[abs(l)-1]*signs[abs(l)-1]*(1 if l>0 else -1) for l in c] for c in cs]
        rng.shuffle(cs);cases.append((n,cs,'SAT' if truth(n,cs) else 'UNSAT'))
    base=['--experimental-parity-lrat']
    lift=['--experimental-lifted-probe','--probe-start','0']
    delay=['--experimental-deep-minimize','--deep-minimize-start','131072']
    arms=[('control',[]),('parity',base),('lift',base+lift),('delay',base+delay),('combined',base+lift+delay),('zero',base+lift+delay+['--parity-budget','0','--probe-budget','0','--deep-minimize-budget','0'])]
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
                assert s['probe_work']<=1000000*s['probe_rounds']
                if s['conflicts']<131072:assert s['deep_minimize_work']==0
                units+=s['lifted_units'];equivs+=s['lifted_equivalences'];paired+=s['lifted_pairs'];failed+=s['lifted_failed']
                if expected=='SAT':
                    ok,detail=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                    assert s['proof_format']=='drat'
                    sat_proof_rup(cs,proof,n)
                else:
                    ok,detail=verify_native_unsat(drat,lrat,cnf,proof,300,s,'--experimental-parity-lrat' in extra)
                    if s['proof_format']=='lrat':algebraic+=1
                    elif name in ('parity','lift','delay','combined'):fallback+=1
                assert ok,detail
                trajectory=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='control':identity=trajectory
                elif name=='zero':
                    assert trajectory==identity and s['deep_minimize_work']==0 and s['parity_work']==0 and s['probe_work']==0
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
    assert units>0 and equivs>0 and paired>0 and failed>0 and algebraic>=160 and fallback>0
    print(f'PASS: {len(rows)} independently certified lifted observations; {algebraic} LRAT refutations; {fallback} DRAT fallbacks; {units} lifted units; {equivs} equivalences; {paired} pairs; {failed} failed literals; format spoof/truncation rejected',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','observations':rows,'lrat':algebraic,'drat_fallback':fallback,'removed':removed,'lifted_units':units,'lifted_equivalences':equivs,'lifted_pairs':paired,'lifted_failed':failed},indent=2)+'\n')
if __name__=='__main__':main()
