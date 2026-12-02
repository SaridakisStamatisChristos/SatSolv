#!/usr/bin/env python3
"""Independent external certification and signed-cycle implication fixtures."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def fixture(i):
    rng=random.Random(20000+i)
    n=8
    # Cycle implies x1=x2=not x3=x4, but missing direct binary links.
    rows=[[-1,2],[-2,-3],[3,4],[-4,1]]
    # Two independent hard inconsistent clauses over variables 5..8.
    # No root unit propagation contradiction; candidate still must prove UNSAT.
    if i>=16:
        for mask in range(16):
            rows.append([v if mask&(1<<(v-5)) else -v for v in range(5,9)])
    elif i!=0:
        for _ in range(8):
            c=[v if rng.randrange(2) else -v for v in rng.sample(range(5,9),3)]
            if not any(l>0 for l in c):c[0]=-c[0]
            rows.append(c)
    if i not in (0,16):
        order=list(range(1,n+1));rng.shuffle(order)
        signs=[rng.choice([-1,1]) for _ in order]
        rows=[[(1 if l>0 else -1)*order[abs(l)-1]*signs[abs(l)-1] for l in c] for c in rows]
        rng.shuffle(rows)
    return n,rows

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];pairs=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache',
                '--experimental-split-probe','--split-probe-start','0','--split-probe-budget','100000']
        for i in range(32):
            n,cs=fixture(i);sat=truth(n,cs);assert sat==(i<16)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            baseline=None
            for name,flags in [('baseline',[]),('deferred',['--experimental-split-equivalence','--split-equivalence-start','1000000']),('candidate',['--experimental-split-equivalence','--split-equivalence-start','0'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],10,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name=='deferred':assert traj==baseline and s['split_equivalence_pairs']==s['split_equivalence_binaries']==0
                if name=='candidate':
                    assert s['split_probe_work']<=100000 and s['split_probe_rounds']==1
                    assert s['split_equivalence_pairs']<=s['split_equivalence_binaries']<=2*s['split_equivalence_pairs']
                    pairs+=s['split_equivalence_pairs']
                    if i==0:assert s['split_equivalence_pairs']>0
                row={'case':i,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'pairs':s['split_equivalence_pairs'],'binaries':s['split_equivalence_binaries']}
                rows.append(row);print('SPLIT_EQUIVALENCE_RESULT '+json.dumps(row),flush=True)
    assert len(rows)==96 and pairs>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'pairs':pairs},indent=2)+'\n')
if __name__=='__main__':main()
