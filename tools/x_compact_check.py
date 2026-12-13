#!/usr/bin/env python3
"""Compact native lane: exhaustive truth, adversarial parser, original proof/model."""
import argparse,itertools,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def pigeon(p):
    h=p-1;v=lambda i,j:1+i*h+j
    rows=[[v(i,j) for j in range(h)] for i in range(p)]
    rows.extend([-v(i,j),-v(k,j)] for j in range(h) for i in range(p) for k in range(i+1,p))
    return p*h,rows

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    p.add_argument('--sanitizer',action='store_true',help='ASan shadow memory requires no RLIMIT_AS; diagnostic tests only')
    a=p.parse_args();rows=[];rng=random.Random(0x58434F4D);learned=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        checker=Path(__file__).resolve().parent/'check_model.py'
        def run(flags=[]):
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            return benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--experimental-x-compact',*flags],30,0 if a.sanitizer else 4*1024**3)
        def execute(n,cs,sat,seed=1,label='tiny'):
            nonlocal learned
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            r=run(['--seed',str(seed)])
            assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),(label,n,cs,r)
            s=json.loads(stats.read_text())
            assert s['compact_path']==1 and s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
            if sat:ok,d=benchmark.verify_sat(checker,cnf,r['stdout'],root)
            else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,30)
            assert ok,(label,n,cs,d)
            learned+=s['learnt_clauses'];rows.append({'case':label,'seed':seed,'sat':sat,'learnt':s['learnt_clauses'],'storage_bytes':s['compact_storage_bytes'],'verified':True})
        universe=[(1,),(-1,),(2,),(-2,),(1,2),(1,-2),(-1,2),(-1,-2)]
        for mask in range(256):
            cs=[universe[i] for i in range(8) if mask&(1<<i)];execute(2,cs,truth(2,cs))
        for i in range(320):
            n=rng.randrange(1,9);cs=[]
            for _ in range(rng.randrange(0,40)):
                cs.append([rng.choice((-1,1))*rng.randint(1,n) for _ in range(rng.randrange(0,6))])
            execute(n,cs,truth(n,cs),1 if i%2 else 17,'random')
        for p in (4,5,6):
            n,cs=pigeon(p);execute(n,cs,False,1,'pigeonhole')
        for n,cs in [(0,[]),(0,[[]]),(3,[[1,1],[-1,2],[3,-3]]),(4,[[1,2],[1,-2],[-1,2],[-1,-2]])]:
            execute(n,cs,truth(n,cs),3,'edge')
        for bad in ['p cnf 1 1\n1\n','p cnf 1 1\n2 0\n','p cnf 1 0\n1 0\n','p cnf 1 1\np cnf 1 1\n1 0\n','p cnf 1 1\n-2147483648 0\n','1 0\n']:
            cnf.write_text(bad);r=run();assert r['exit_code']==2,r
        cnf.write_text('p cnf 1 1\n1 0\n');r=run(['--experimental-x-cooperate']);assert r['exit_code']==2,r
        # A nontrivial planted chain with half a million variables stresses
        # the compact storage layout without touching competition data.
        n=500000
        with cnf.open('w') as f:
            f.write(f'p cnf {n} {n}\n1 0\n')
            for v in range(1,n):f.write(f'{-v} {v+1} 0\n')
        r=run(['--time-limit','30']);assert r['exit_code']==10,r['stderr']
        s=json.loads(stats.read_text());assert s['compact_storage_bytes']<128*1024**2,s
        ok,d=benchmark.verify_sat(checker,cnf,r['stdout'],root);assert ok,d
        rows.append({'case':'500k-chain','verified':True,'storage_bytes':s['compact_storage_bytes'],'sat':True})
        assert learned>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'learned_total':learned,'rejected_inputs':7},indent=2)+'\n')
    print('PASS compact native lane',len(rows),'independent outcomes;',learned,'learned clauses; 7 rejected inputs')
if __name__=='__main__':main()
