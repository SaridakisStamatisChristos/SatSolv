#!/usr/bin/env python3
"""Omega A1: paired instrumentation falsification on generated CNFs only."""
import argparse
import hashlib
import json
import resource
import tempfile
from pathlib import Path
import benchmark
from x_compact_check import pigeon
from exhaustive_check import truth
from proof_formats import verify_native_unsat

COUNTERS = ('conflicts','decisions','propagations','restarts','learnt_clauses',
            'deleted_learnt_clauses','max_trail','proof_bytes')
PHASES = {'setup','propagation','analysis','backtrack','reduction','compaction',
          'branch','insert','proof','inprocessing','heuristics','other','finalization','preprocessing','local_search','allocation'}

def cpu():
    r=resource.getrusage(resource.RUSAGE_CHILDREN)
    return r.ru_utime+r.ru_stime

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('binary','drat-trim','lrat-check','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    binary=a.binary.resolve()
    checker=a.drat_trim.resolve()
    lrat=a.lrat_check.resolve()
    rows=[]
    cases=[('sat-chain',10000,[[1]]+[[-i,i+1] for i in range(1,10000)],True),
           ('empty-sat',0,[],True),('empty-unsat',0,[[]],False),
           ('root-unsat',1,[[1],[-1]],False),
           ('mixed-sat',4,[[1,2],[-1,3],[-2,4],[-3,4]],True)]
    for p in (4,5,6):
        n,cs=pigeon(p)
        cases.append(('pigeon-'+str(p),n,cs,False))
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        cnf=root/'original.cnf'
        for i,(name,n,cs,sat) in enumerate(cases):
            if n<=8:
                assert truth(n,cs)==sat
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            for lane in ('compact','hybrid'):
                observations={}
                for enabled in ((False,True) if i%2==0 else (True,False)):
                    proof=root/'proof'
                    stats=root/'stats.json'
                    proof.unlink(missing_ok=True)
                    stats.unlink(missing_ok=True)
                    cmd=[str(binary),str(cnf),'--experimental-x-'+lane,'--seed','1',
                         '--proof',str(proof),'--stats-json',str(stats)]
                    if lane=='compact' and name.startswith('pigeon-'):
                        cmd.extend(('--x-compact-gc-clauses','8'))
                    if enabled:
                        cmd.append('--profile-core')
                    begin=cpu()
                    run=benchmark.run_cmd(cmd,60,4*1024**3)
                    elapsed_cpu=cpu()-begin
                    assert not run['timed_out'] and not run['crashed'] and run['exit_code']==(10 if sat else 20),(name,lane,enabled,run)
                    st=json.loads(stats.read_text())
                    assert st['compact_path']==int(lane=='compact'),st
                    assert st['proof_bytes']==proof.stat().st_size,st
                    if sat:
                        ok,detail=benchmark.verify_sat(Path(__file__).with_name('check_model.py'),cnf,run['stdout'],root)
                    else:
                        ok,detail=verify_native_unsat(checker,lrat,cnf,proof,300,st,lane=='hybrid')
                    assert ok,(name,lane,enabled,detail)
                    phases=st['profile_ns']
                    assert set(phases)==PHASES and all(type(v) is int and v>=0 for v in phases.values()),st
                    if enabled:
                        total=sum(phases.values())
                        assert total>0 and st['profile_clock_switches']>0,st
                        assert abs(total/1e9-st['solve_seconds'])<=max(.02,.01*st['solve_seconds']),st
                        if lane=='compact' and name=='sat-chain':
                            assert st['watch_visits']>=9999 and st['binary_edges_scanned']>=9999,st
                    else:
                        assert not any(phases.values()) and not st['profile_clock_switches'],st
                    observations[enabled]={'stats':st,'cpu_seconds':elapsed_cpu,
                        'proof_sha256':hashlib.sha256(proof.read_bytes()).hexdigest(),
                        'model_lines':[x for x in run['stdout'].splitlines() if x.startswith('v ')],
                        'verified':True,
                        'propagations_per_cpu_second':st['propagations']/elapsed_cpu if elapsed_cpu>0 else None}
                off,on=observations[False],observations[True]
                assert all(off['stats'][k]==on['stats'][k] for k in COUNTERS),(name,lane,off,on)
                assert off['proof_sha256']==on['proof_sha256'] and off['model_lines']==on['model_lines'],(name,lane)
                rows.append({'case':name,'lane':lane,'sat':sat,'off':off,'on':on})
    a.output.write_text(json.dumps({'status':'PASS','pairs':len(rows),'observations':2*len(rows),
        'binary_sha256':hashlib.sha256(binary.read_bytes()).hexdigest(),
        'checker_sha256':{'drat':hashlib.sha256(checker.read_bytes()).hexdigest(),
                          'lrat':hashlib.sha256(lrat.read_bytes()).hexdigest()},
        'final_data_accessed':False,'rows':rows},indent=2)+'\n')
    print('PASS Omega A1 paired instrumentation',len(rows),'pairs')
if __name__=='__main__':
    main()
