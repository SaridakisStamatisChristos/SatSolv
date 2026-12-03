#!/usr/bin/env python3
"""Paired exact v22/R7 binary attribution and adaptive hybrid ablations. No promotion."""
import argparse
import hashlib
import json
import re
from pathlib import Path
from r7_research import DEV, KISSAT, read, require, score, sha, write
V22='1b5fe321df884a8948bf0796f96dd946a70ca9f0'
R7='d88fcee903cbc1cb73e5ea0fdffd2b72393a834c'
from current_v19_gate import retention
from mixed_campaign import validate_record


def arm_specs(base, binary, commit, kissat, v22, r7):
    def arm(name, extra=(), path=binary, pin=commit):
        return {'name':name,'kind':'satsolv','binary':path,'source_commit':pin,'flags':base+list(extra)}
    # Two immutable historical binaries separate current disabled-feature
    # overhead from genuine algorithmic differences. No old R7 experimental
    # features are enabled other than the separately measured work trigger.
    return [
        arm('control'),
        arm('v22',path=v22,pin=V22),
        arm('r7',path=r7,pin=R7),
        arm('tick',['--experimental-walk-tick-trigger']),
        arm('reduced',['--experimental-walk-reduced']),
        arm('repair',['--experimental-walk-repair']),
        arm('adaptive',['--experimental-walk-adaptive']),
        arm('probabilistic',['--experimental-walk-probabilistic']),
        arm('candidate',['--experimental-walk-reduced','--experimental-walk-repair','--experimental-walk-adaptive','--experimental-walk-probabilistic']),
        {'name':'kissat','kind':'kissat','binary':kissat,'source_commit':KISSAT,'flags':[]}
    ]

def corpus(manifest, baseline):
    require(sha(manifest) == DEV == baseline['manifest_sha256'], 'frozen manifest pin')
    require(baseline['source_commit'] == '6fc20a222624403506035fe04a64a0908da65944' and baseline['qualification_run'] == 46977561360, 'baseline pin')
    require(len(set(baseline['solved_instances'])) == 16, 'baseline coverage')
    cases = read(manifest)['instances']
    require(len(cases) == 30 and len({c['name'] for c in cases}) == 30, 'corpus count')
    return cases


def prepare(a):
    baseline = read(a.baseline); cases = corpus(a.manifest, baseline)[a.shard::6]
    require(0 <= a.shard < 6, 'invalid shard')
    require(not a.shard_manifest.exists() and not a.config.exists(), 'refusing overwrite')
    a.shard_manifest.write_text(json.dumps({'count': len(cases), 'instances': cases}))
    base = baseline['flags'] + ['--experimental-quotient-reach']
    arms = arm_specs(base, str(a.binary.resolve()), a.commit, str(a.kissat.resolve()), str(a.v22.resolve()), str(a.r7.resolve()))
    write(a.config, {'manifest_sha256': sha(a.shard_manifest), 'instance_count': len(cases), 'arms': arms})


def aggregate(a):
    baseline = read(a.baseline); cases = corpus(a.manifest, baseline)
    base = baseline['flags'] + ['--experimental-quotient-reach']
    expected = arm_specs(base, '', a.commit, '', '', '')
    names = [x['name'] for x in expected]
    rows = []; environments = {}
    for shard in range(6):
        subset = cases[shard::6]
        d = read(a.directory/f'hybrid-result-{shard}.json')
        pins = d['pins']; env = d['environment']; actual = pins['config']['arms']
        require(d['certification']['passed'] and not d['certification']['violations'], 'invalid certification')
        require(pins['harness_commit'] == a.commit and pins['proof_contract'] == 'explicit-mixed-v1', 'harness identity')
        shard_hash = hashlib.sha256(json.dumps({'count': len(subset), 'instances': subset}).encode()).hexdigest()
        require(pins['manifest_sha256'] == shard_hash == pins['config']['manifest_sha256'] and pins['config']['instance_count'] == len(subset), 'shard manifest identity')
        require((env['solver_seconds'], env['proof_seconds'], env['memory_gib'], env['seed'], env['order_offset']) == (60,300,4,1,shard), 'resource/order contract')
        require(len(actual) == len(expected), 'arm count')
        for x,y in zip(actual,expected):
            require(all(x[k]==y[k] for k in ('name','kind','source_commit','flags')), 'arm drift')
            require(bool(re.fullmatch(r'[0-9a-f]{64}',x['binary_sha256'])), 'binary hash')
        require(len({x['binary_sha256'] for x in actual if x['source_commit']==a.commit})==1, 'not a same-binary ablation')
        require(all(re.fullmatch(r'[0-9a-f]{64}',pins[k]) for k in ('drat_trim_sha256','lrat_check_sha256')), 'checker hashes')
        require(len(d['rows']) == len(subset), 'incomplete shard')
        for index,(row,item) in enumerate(zip(d['rows'],subset)):
            require((row['instance'],row['sha256'],row['expected']) == (item['name'],item['sha256'],item['expected']), 'case drift')
            require(set(row['solvers'])==set(names), 'arm coverage')
            offset=index+shard; rotation=offset%len(names)
            order=names[rotation:]+names[:rotation]
            if (offset//len(names))%2:order.reverse()
            require(row['execution_order']==order, 'order drift')
            for arm in expected:
                record=row['solvers'][arm['name']]
                require(record['kind']==arm['kind'] and validate_record(record,item['expected']) is None, 'invalid result')
                if record['result']=='UNSAT':
                    fmt=record['verification']['proof_format']
                    require(fmt in ('drat','lrat'), 'proof format')
                    if fmt=='lrat':
                        require(arm['kind']=='satsolv' and record['stats']['proof_format']=='lrat' and record['stats']['parity_refuted']==1 and record['stats']['conflicts']==0,'LRAT provenance')
            rows.append(row)
        environments[str(shard)]={'environment':env,'binary_hashes':[x['binary_sha256'] for x in actual],'checker_hashes':[pins['drat_trim_sha256'],pins['lrat_check_sha256']]}
    require(len(rows)==30 and len({r['instance'] for r in rows})==30, 'corpus coverage')
    metrics={name:score(rows,name) for name in names}
    comparisons={}
    for name in names:
        if name in ('control','kissat','v22','r7'):continue
        gate=retention({r['instance']:{'candidate':r['solvers'][name],'kissat':r['solvers']['kissat']} for r in rows},baseline)
        gate['paired_control_losses']=metrics[name]['losses']
        gate['paired_control_gains']=metrics[name]['gains']
        gate['eligible_for_confirmation']=gate['successor_gate'] and gate['strict_kissat_numerical_superiority'] and not metrics[name]['losses'] and metrics[name]['par2']<=metrics['control']['par2']
        comparisons[name]=gate
    # Compare deterministic counters where final telemetry exists. A timeout
    # with no stats is missing evidence, not proof the lane never ran.
    trajectory_keys=('conflicts','decisions','propagations','restarts','walk_initial_unsat','walk_best_unsat','walk_work','walk_flips')
    attribution=[]
    for row in rows:
        recs=row['solvers']; native={}
        for name in names:
            if name=='kissat':continue
            rec=recs[name]; stats=rec.get('stats') or {}
            native[name]={'result':rec['result'],'elapsed':rec['elapsed'],'has_stats':bool(stats),
                          'trajectory':{k:stats[k] for k in trajectory_keys if k in stats},
                          'walk':{k:v for k,v in stats.items() if k.startswith('walk_')},
                          'congruence_equivalences':stats.get('congruence_equivalences')}
        attribution.append({'instance':row['instance'],'expected':row['expected'],'native':native})
    out={'metrics':metrics,'comparisons':comparisons,'shards':environments,'attribution':attribution,'promotion_authorized':False,'general_sota_established':False}
    write(a.output,out)
    print(json.dumps({k:v for k,v in out.items() if k not in ('shards','attribution')},indent=2))


def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    for command in ('prepare','aggregate'):
        q=sub.add_parser(command)
        q.add_argument('--manifest',type=Path,required=True);q.add_argument('--baseline',type=Path,required=True);q.add_argument('--commit',required=True)
        if command=='prepare':
            q.add_argument('--shard',type=int,required=True)
            for name in ('binary','kissat','v22','r7','shard-manifest','config'):q.add_argument('--'+name,type=Path,required=True)
        else:
            q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    a=p.parse_args();(prepare if a.command=='prepare' else aggregate)(a)
if __name__=='__main__':main()
