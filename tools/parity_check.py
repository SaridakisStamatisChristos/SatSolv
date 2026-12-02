#!/usr/bin/env python3
"""Independent DRAT and original-model certification for extracted parity rows."""
import argparse,itertools,json,random,subprocess,tempfile,time
from pathlib import Path
import benchmark

def xor_row(vs,rhs):
    return [[-v if bits[i] else v for i,v in enumerate(vs)]
            for bits in itertools.product((0,1),repeat=len(vs)) if sum(bits)%2!=rhs]

def graph(n,odd,seed):
    # Cycle plus independent randomized perfect matching. Connected and
    # cubic even if distinct variables happen to form parallel edges.
    rng=random.Random(seed)
    perm=list(range(n));rng.shuffle(perm)
    matching=[0]*n
    for j in range(0,n,2):
        matching[perm[j]]=matching[perm[j+1]]=n+1+j//2
    charges=[rng.randrange(2) for _ in range(n)]
    charges[-1]^=sum(charges)%2^odd
    cs=[]
    for i in range(n):
        cs.extend(xor_row([i+1,(i+n-1)%n+1,matching[i]],charges[i]))
    rng.shuffle(cs)
    return n+n//2,cs

def truth(n,cs):
    return any(all(any((l>0)==bits[abs(l)-1] for l in c) for c in cs)
               for bits in itertools.product((False,True),repeat=n))

def run_case(a,root,n,cs,expected,extra,seconds):
    cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
    cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
    cmd=[str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),
         '--experimental-fast-core','--experimental-literal-cache',*extra]
    record=benchmark.run_cmd(cmd,seconds,4*1024**3)
    result='TIMEOUT' if record['timed_out'] else benchmark.classify(record['stdout'])
    if result!=expected:
        if stats.exists(): print('PARITY_FAILURE_ACTIVITY '+stats.read_text(),flush=True)
        raise RuntimeError(f'expected {expected}, got {result}: {record["stderr"]}')
    data=json.loads(stats.read_text())
    assert data['proof_bytes']==proof.stat().st_size
    start=time.monotonic()
    if expected=='SAT':
        ok,detail=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,record['stdout'],root)
    else:
        ok,detail=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
    if not ok:raise RuntimeError(f'independent verification failed {detail}')
    return {'result':result,'seconds':record['elapsed'],'verification_seconds':time.monotonic()-start,
            'proof_bytes':proof.stat().st_size,'stats':data},(record['stdout'],proof.read_bytes(),tuple(data[k] for k in ('conflicts','decisions','propagations','restarts')))

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--binary',type=Path,required=True)
    p.add_argument('--drat-trim',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--scale',type=int,default=0)
    p.add_argument('--compact',action='store_true')
    p.add_argument('--locality',action='store_true')
    p.add_argument('--sliced',action='store_true')
    a=p.parse_args()
    records=[]
    parity_flag='--experimental-parity-sliced' if a.sliced else ('--experimental-parity-locality' if a.locality else ('--experimental-parity-compact' if a.compact else '--experimental-parity'))
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        if a.scale:
            n,cs=graph(a.scale,1,29118)
            rec,_=run_case(a,root,n,cs,'UNSAT',[parity_flag,'--time-limit','50'],60)
            assert rec['stats']['parity_refuted']==1 and rec['stats']['conflicts']==0
            records.append(rec)
            print('PARITY_SCALE '+json.dumps({'vertices':a.scale,'seconds':rec['seconds'],'verification_seconds':rec['verification_seconds'],'proof_bytes':rec['proof_bytes'],'extensions':rec['stats']['parity_extensions'],'records':rec['stats']['parity_proof_clauses'],'deletions':rec['stats']['parity_deletions']}),flush=True)
        else:
            rng=random.Random(310451)
            for i in range(80):
                if i%4==0:
                    n,cs=graph(6,1,i)
                    force=True
                elif i%4==1:
                    n,cs=graph(6,0,i)
                    force=False
                elif i%4==2:
                    n=6;cs=xor_row([1,2,3],0)+xor_row([2,3,4],0)+xor_row([1,4],1)+xor_row([4,5,6],0)
                    force=True
                else:
                    n=6;cs=[]
                    for _ in range(12):
                        vs=rng.sample(range(1,n+1),rng.randint(1,4))
                        cs.append([v*rng.choice((-1,1)) for v in vs])
                    force=False
                if i%5==0:cs.append(cs[0][:])
                if i%7==0:cs.append([1,-1])
                for c in cs:rng.shuffle(c)
                rng.shuffle(cs)
                expected='SAT' if truth(n,cs) else 'UNSAT'
                identity=None
                for name,extra in [('control',[]),('parity',[parity_flag]),('zero',[parity_flag,'--parity-budget','0'])]:
                    rec,current=run_case(a,root,n,cs,expected,extra,30)
                    stats=rec['stats']
                    if name=='control':identity=current
                    elif name=='zero':
                        assert current==identity and stats['parity_work']==0
                    elif force:assert stats['parity_refuted']==1 and stats['conflicts']==0
                    if stats['parity_refuted']:assert expected=='UNSAT'
                    records.append({'case':i,'arm':name,'truth':expected,'verified':True,'refuted':stats['parity_refuted']})
            assert sum(x['refuted'] for x in records)>=40
            print(f'PASS: {len(records)} independently certified parity observations; {sum(x["refuted"] for x in records)} algebraic refutations',flush=True)
    a.output.write_text(json.dumps({'status':'PASS','observations':records},indent=2)+'\n')
if __name__=='__main__':main()
