#!/usr/bin/env python3
"""Fixed three-repeat audit of the qualified v19 source; never a successor gate."""
import argparse
import hashlib
import json
import re
import statistics
from pathlib import Path
from current_v19_gate import eligible, load_rows, require, retention

REPEATS = (0, 1, 2)
SHARDS = tuple(range(6))
SOURCE = '6fc20a222624403506035fe04a64a0908da65944'
MANIFEST = '7ef151bdfce7cd0344e27643446f2509823b43432a64292661a6de86ceb26a53'

def summarize(repeats, baseline):
    require(len(repeats)==len(REPEATS),'missing or extra repetitions')
    names=set(repeats[0])
    require(len(names)==30 and all(set(rows)==names for rows in repeats),'repeat corpus mismatch')
    per_repeat=[retention(rows,baseline) for rows in repeats]
    per_case={}
    for name in sorted(names):
        case={}
        for arm in ('candidate','kissat'):
            records=[rows[name][arm] for rows in repeats]
            timings=[r['elapsed'] if eligible(r) else 120 for r in records]
            telemetry=[]
            for r in records:
                s=r.get('stats') or {}
                telemetry.append({k:s.get(k) for k in ('conflicts','decisions','propagations','restarts',
                    'walk_attempts','walk_work','walk_flips','walk_initial_unsat','walk_best_unsat','walk_found',
                    'congruence_equivalences','split_probe_work','split_probe_units')})
            case[arm]={'solved_repeats':sum(eligible(r) for r in records),
                'results':[r['result'] for r in records],'elapsed':[r['elapsed'] for r in records],
                'median_penalized_seconds':statistics.median(timings),'telemetry':telemetry}
        per_case[name]=case
    stable=[name for name,x in per_case.items() if x['candidate']['solved_repeats']==len(REPEATS)]
    unstable=[name for name,x in per_case.items() if 0<x['candidate']['solved_repeats']<len(REPEATS)]
    prior=set(baseline['solved_instances'])
    all_retained=all(x['retention_gate'] for x in per_repeat)
    all_superior=all(x['strict_kissat_numerical_superiority'] for x in per_repeat)
    return {'repeat_count':len(REPEATS),'seed':1,'per_repeat':per_repeat,
        'stable_candidate_solves':stable,'unstable_candidate_solves':unstable,
        'unreproduced_baseline':sorted(prior-set(stable)),
        'retention_every_repeat':all_retained,'strict_superiority_every_repeat':all_superior,
        'repeatability_gate':all_retained and all_superior,
        'per_case':per_case,'statistical_superiority_established':False,
        'general_sota_established':False,'successor_qualified':False}

def read_audit(manifest,baseline,directory,commit):
    require(baseline['source_commit']==SOURCE,'qualified source pin')
    require(hashlib.sha256(manifest.read_bytes()).hexdigest()==MANIFEST,'manifest pin')
    repeats=[];hardware={}
    # Each shard builds once, then executes all three repetitions sequentially.
    # Require identical binary/checker hashes, environment and arm order within shard.
    for shard in SHARDS:
        pins0=None;env0=None;orders0=None
        for repeat in REPEATS:
            p=directory/f'repeat-{repeat}'/f'sparse-hall-result-{shard}.json'
            d=json.loads(p.read_text());pins=d['pins'];env=d['environment']
            arms=pins['config']['arms']
            hashes=[a['binary_sha256'] for a in arms]+[pins['drat_trim_sha256'],pins['lrat_check_sha256']]
            require(all(re.fullmatch(r'[0-9a-f]{64}',h) for h in hashes),'bad hash')
            require(arms[0]['source_commit']==SOURCE,'wrong solver source')
            require(env['order_offset']==shard,'arm order offset')
            identity=(hashes,pins['manifest_sha256'],pins['harness_commit'])
            orders=[x['execution_order'] for x in d['rows']]
            if repeat==0:pins0,env0,orders0=identity,env,orders
            else:require(identity==pins0 and env==env0 and orders==orders0,'within-shard identity drift')
        hardware[str(shard)]={'environment':env0,'binary_and_checker_sha256':pins0[0]}
    for repeat in REPEATS:
        repeats.append(load_rows(manifest,baseline,directory/f'repeat-{repeat}',commit,solver_commit=SOURCE))
    result=summarize(repeats,baseline);result['shards']=hardware
    result['source_commit']=SOURCE;result['harness_commit']=commit
    return result

def main():
    p=argparse.ArgumentParser()
    for flag in ('manifest','baseline','directory','output'):p.add_argument('--'+flag,type=Path,required=True)
    p.add_argument('--commit',required=True)
    a=p.parse_args();b=json.loads(a.baseline.read_text())
    out=read_audit(a.manifest,b,a.directory,a.commit)
    a.output.write_text(json.dumps(out,indent=2)+'\n')
    print(json.dumps({k:v for k,v in out.items() if k!='per_case'},indent=2))
if __name__=='__main__':main()
