#!/usr/bin/env python3
"""Profile diagnostic with graceful stats capture, independent of competitive gates."""
import argparse,json,math,platform,tempfile
from pathlib import Path
import benchmark

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--manifest',type=Path,required=True)
    p.add_argument('--root',type=Path,required=True)
    p.add_argument('--binary',type=Path,required=True)
    p.add_argument('--drat-trim',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--order',type=int,choices=(0,1),default=0)
    a=p.parse_args()
    items=json.loads(a.manifest.read_text())['instances']
    assert len(items)==1
    item=items[0]
    cnf=(a.root/item['path']).resolve()
    assert benchmark.sha256(cnf)==item['sha256']
    binary=a.binary.resolve()
    checker=Path(__file__).resolve().parent/'check_model.py'
    result={'kind':'diagnostic-only','case':item['name'],'source_commit':benchmark.git_commit(Path('.')),
            'binary_sha256':benchmark.sha256(binary),'cnf_sha256':item['sha256'],
            'internal_seconds':8,'outer_seconds':20,'memory_gib':4,'platform':platform.platform(),'arms':{}}
    with tempfile.TemporaryDirectory() as d:
        work=Path(d)
        arms=[('control',[]),('fast_core',['--experimental-fast-core']),
              ('fast_bcp',['--experimental-fast-core','--experimental-fast-bcp']),
              ('literal_cache',['--experimental-fast-core','--experimental-literal-cache'])]
        if a.order: arms.reverse()
        for name,extra in arms:
            proof=work/'trace.drat';stats=work/'stats.json'
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            cmd=[str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),
                 '--time-limit','8','--seed','1','--telemetry','--profile-core',
                 '--experimental-target-phases','--search-warmup','1000000',*extra]
            row=benchmark.run_cmd(cmd,20,4*1024**3)
            if row['timed_out'] or row['crashed'] or not stats.exists():
                raise RuntimeError(f'{name}: failed diagnostic completion {row["stderr"]}')
            logical=benchmark.classify(row['stdout'])
            expected_exit={'SAT':10,'UNSAT':20,'UNKNOWN':0}[logical]
            assert row['exit_code']==expected_exit
            counts=json.loads(stats.read_text())
            assert counts['result']==logical
            assert counts['proof_bytes']==proof.stat().st_size
            assert counts['profile_clock_switches']>0
            elapsed=counts['solve_seconds']
            phases=counts['profile_ns']
            total=sum(phases.values())
            assert all(isinstance(v,int) and v>=0 for v in phases.values())
            assert math.isfinite(elapsed) and elapsed>0 and abs(total/1e9-elapsed)<max(0.01,elapsed*0.01)
            if logical=='SAT':
                ok,verification=benchmark.verify_sat(checker,cnf,row['stdout'],work)
            elif logical=='UNSAT':
                ok,verification=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
            else:
                ok,verification=None,{'reason':'graceful UNKNOWN, no definitive claim'}
            if logical!='UNKNOWN' and (not ok or logical!=item['expected']):
                raise RuntimeError(f'{name}: incorrect or uncertified result')
            result['arms'][name]={'stats':counts,'result':logical,'verified':ok,'verification':verification,'command':cmd}
            a.output.write_text(json.dumps(result,indent=2)+'\n')
            summary={'case':item['name'],'arm':name,'result':logical,'seconds':elapsed,
                     'conflicts':counts['conflicts'],'conflicts_per_sec':round(counts['conflicts']/elapsed),
                     'propagations_per_sec':round(counts['propagations']/elapsed),
                     'phase_pct':{k:round(v*100/total,2) for k,v in sorted(phases.items(),key=lambda x:-x[1])},
                     'proof_bytes':counts['proof_bytes'],'live_clauses':counts['live_clauses']}
            print('PROFILE_RESULT '+json.dumps(summary),flush=True)
if __name__=='__main__': main()
