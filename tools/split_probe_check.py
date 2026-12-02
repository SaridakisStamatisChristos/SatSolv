#!/usr/bin/env python3
"""Independent external proof/model validation of common-consequence probes."""
import argparse,json,random,tempfile
from pathlib import Path
import benchmark
from exhaustive_check import truth

def fixture(i):
    rng=random.Random(19000+i)
    n=8
    # Common unit 4 from both signs of variable 1.
    rows=[[-1,2],[1,3],[-2,4],[-3,4]]
    if i>=16: rows.extend([[-4,5],[-4,-5]])
    elif i!=0:
        planted=[1,2,3,4,5,6,7,8]
        for _ in range(12):
            c=[v if rng.randrange(2) else -v for v in rng.sample(range(5,9),3)]
            if not any(l in planted for l in c):c[0]=-c[0]
            rows.append(c)
    if i not in (0,16):
        order=list(range(1,n+1));rng.shuffle(order)
        signs=[rng.choice([-1,1]) for _ in order]
        rows=[[ (1 if l>0 else -1)*order[abs(l)-1]*signs[abs(l)-1] for l in c] for c in rows]
        rng.shuffle(rows)
    return n,rows

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[];derived=0;common=0
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof.drat';stats=root/'stats.json'
        common_flags=['--no-congruence','--experimental-fast-core','--experimental-literal-cache']
        for i in range(32):
            n,cs=fixture(i);sat=truth(n,cs);assert sat==(i<16)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            baseline=None
            for name,flags in [('baseline',[]),('zero',['--experimental-split-probe','--split-probe-start','0','--split-probe-budget','0']),('candidate',['--experimental-split-probe','--split-probe-start','0','--split-probe-budget','100000'])]:
                proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common_flags,*flags],10,4*1024**3)
                assert not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),r
                s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size and s['proof_format']=='drat'
                if sat:ok,d=benchmark.verify_sat(Path(__file__).resolve().parent/'check_model.py',cnf,r['stdout'],root)
                else:ok,d=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,10)
                assert ok,d
                traj=(r['stdout'],proof.read_bytes(),tuple(s[k] for k in ('conflicts','decisions','propagations','restarts')))
                if name=='baseline':baseline=traj
                if name=='zero':assert traj==baseline and s['split_probe_rounds']==s['split_probe_work']==0
                if name=='candidate':
                    assert s['split_probe_rounds']==1 and s['split_probe_work']<=100000
                    derived+=s['split_probe_units'];common+=s['split_probe_binaries']//2
                    if i==0:assert s['split_probe_binaries']>=2 and s['split_probe_units']>=1
                    if i==16:assert s['split_probe_units']>=1
                row={'case':i,'arm':name,'truth':'SAT' if sat else 'UNSAT','verified':True,'units':s['split_probe_units'],'binaries':s['split_probe_binaries']}
                rows.append(row);print('SPLIT_PROBE_RESULT '+json.dumps(row),flush=True)
    assert len(rows)==96 and derived>0 and common>0
    a.output.write_text(json.dumps({'status':'PASS','rows':rows,'units':derived,'common':common},indent=2)+'\n')
if __name__=='__main__':main()
