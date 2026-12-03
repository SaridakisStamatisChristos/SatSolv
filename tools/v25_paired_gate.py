#!/usr/bin/env python3
"""Prespecified paired qualification. Historic retention remains a hard gate."""
import argparse,hashlib,json,re
from pathlib import Path
from current_v19_gate import require,eligible,retention
from mixed_campaign import validate_record

SOURCE='6fc20a222624403506035fe04a64a0908da65944'
QUOTIENT='1b5fe321df884a8948bf0796f96dd946a70ca9f0'
KISSAT='8af8e56f174b778aef3aa45af9f739b2a5f492c2'
MANIFEST='7ef151bdfce7cd0344e27643446f2509823b43432a64292661a6de86ceb26a53'
NAMES=('candidate','control','quotient','kissat')
EXTRA=['--experimental-quotient-reach','--experimental-deterministic-walk','--walk-start-conflicts','500000']
REPEATS=range(3)

def summarize(repeats,baseline):
    require(len(repeats)==3,'repeat count')
    names=set(repeats[0])
    require(len(names)==30 and all(set(r)==names for r in repeats),'repeat corpus')
    require(all(set(v)==set(NAMES) for rows in repeats for v in rows.values()),'arm coverage')
    reports=[]
    for rows in repeats:
        report=retention(rows,baseline)
        metrics={}
        for arm in NAMES:
            obs=[v[arm] for v in rows.values()]
            metrics[arm]={'solved':sum(eligible(x) for x in obs),'par2':sum(x['elapsed'] if eligible(x) else 120 for x in obs)/30}
        losses=[n for n in sorted(names) if eligible(rows[n]['control']) and not eligible(rows[n]['candidate'])]
        quotient_losses=[n for n in sorted(names) if eligible(rows[n]['quotient']) and not eligible(rows[n]['candidate'])]
        gains=[n for n in sorted(names) if not eligible(rows[n]['control']) and eligible(rows[n]['candidate'])]
        paired=not losses and bool(gains) and metrics['candidate']['par2']<=metrics['control']['par2']
        report.update({'summary':metrics,'paired_control_losses':losses,'paired_control_gains':gains,
                       'paired_quotient_losses':quotient_losses,'paired_control_gate':paired,
                       'promotion_gate':report['successor_gate'] and report['strict_kissat_numerical_superiority'] and paired})
        reports.append(report)
    frequencies={n:{arm:sum(eligible(rows[n][arm]) for rows in repeats) for arm in NAMES} for n in sorted(names)}
    telemetry={n:[{arm:{k:(rows[n][arm].get('stats') or {}).get(k) for k in
        ('walk_attempts','walk_trigger_kind','walk_trigger_conflicts','walk_phase_hash','walk_trigger_ms','walk_initial_unsat','walk_best_unsat','walk_found','walk_work','quotient_reach_enabled','reach_minimize_removed','conflicts','decisions','propagations')} for arm in NAMES if arm!='kissat'} for rows in repeats] for n in sorted(names)}
    # Timing can truncate a deterministic run before its checkpoint; compare
    # only observed rescue entries. Hashes are diagnostics, not proofs.
    mismatches=[]
    for n in sorted(names):
        entries=[x['candidate'] for x in telemetry[n] if x['candidate']['walk_attempts']]
        if len(entries)>1 and len({(x['walk_trigger_conflicts'],x['walk_phase_hash']) for x in entries})!=1:mismatches.append(n)
    return {'repeat_count':3,'per_repeat':reports,'solve_frequencies':frequencies,'rescue_telemetry':telemetry,
        'candidate_phase_mismatches':mismatches,'promotion_gate':all(r['promotion_gate'] for r in reports) and not mismatches,
        'general_sota_established':False,'statistical_superiority_established':False}

def load(manifest,baseline,directory,commit):
    require(hashlib.sha256(manifest.read_bytes()).hexdigest()==MANIFEST==baseline['manifest_sha256'],'manifest pin')
    require(baseline['source_commit']==SOURCE and baseline['qualification_run']==46977561360 and len(set(baseline['solved_instances']))==16,'baseline provenance')
    items=json.loads(manifest.read_text())['instances'];require(len(items)==30,'manifest count')
    flags=baseline['flags']; require(flags==["--experimental-target-phases","--search-warmup","1000000","--experimental-fast-core","--experimental-literal-cache","--experimental-parity-lrat","--experimental-parity-or-collapse","--experimental-parity-cardinality","--experimental-parity-sparse-hall","--experimental-local-walk","--experimental-split-probe"],'baseline flags')
    result=[{} for _ in REPEATS];environments={}
    for shard in range(6):
        cases=items[shard::6];identity=None
        expected_shard_hash=hashlib.sha256(json.dumps({'count':len(cases),'instances':cases}).encode()).hexdigest()
        for repeat in REPEATS:
            d=json.loads((directory/f'repeat-{repeat}'/f'paired-result-{shard}.json').read_text())
            pins=d['pins'];env=d['environment'];arms=pins['config']['arms']
            require(d['certification']['passed'] and not d['certification']['violations'],'certification')
            require(pins['harness_commit']==commit and pins['proof_contract']=='explicit-mixed-v1','harness provenance')
            require(pins['manifest_sha256']==expected_shard_hash==pins['config']['manifest_sha256'] and pins['config']['instance_count']==len(cases),'shard manifest pin')
            require(tuple(a['name'] for a in arms)==NAMES and [a['kind'] for a in arms]==['satsolv']*3+['kissat'],'arm set')
            require([a['source_commit'] for a in arms]==[commit,SOURCE,QUOTIENT,KISSAT],'source pins')
            require([a['flags'] for a in arms]==[flags+EXTRA,flags,flags+['--experimental-quotient-reach'],[]],'flag pins')
            hashes=[a['binary_sha256'] for a in arms]+[pins['drat_trim_sha256'],pins['lrat_check_sha256']]
            require(all(re.fullmatch(r'[0-9a-f]{64}',x) for x in hashes),'binary/checker pins')
            require((env['solver_seconds'],env['proof_seconds'],env['memory_gib'],env['seed'],env['order_offset'])==(60,300,4,1,shard+repeat),'resource/order contract')
            shared=(hashes,{k:v for k,v in env.items() if k!='order_offset'})
            if identity is None:identity=shared
            else:require(identity==shared,'same-runner binary/environment drift')
            require(len(d['rows'])==len(cases),'complete shard')
            for index,(row,case) in enumerate(zip(d['rows'],cases)):
                name=case['name']
                require(row['instance']==name and row['sha256']==case['sha256'] and row['expected']==case['expected'] and name not in result[repeat],'case identity')
                require(set(row['solvers'])==set(NAMES),'record arms')
                offset=index+shard+repeat;rotation=offset%len(NAMES)
                order=list(NAMES[rotation:]+NAMES[:rotation])
                if (offset//len(NAMES))%2:order.reverse()
                require(row['execution_order']==order,'execution order')
                for arm,record in row['solvers'].items():
                    require(record['kind']==('kissat' if arm=='kissat' else 'satsolv') and validate_record(record,case['expected']) is None,'invalid solver record')
                    if record['result']=='UNSAT':
                        fmt=record['verification']['proof_format'];require(fmt in ('lrat','drat'),'proof format')
                        if fmt=='lrat':require(arm!='kissat' and record['stats']['proof_format']=='lrat' and record['stats']['parity_refuted']==1 and record['stats']['conflicts']==0,'LRAT provenance')
                    if arm=='candidate' and record.get('stats'):
                        s=record['stats']
                        if s['walk_attempts']:
                            require(s['walk_attempts']==1 and s['walk_trigger_kind']==1 and s['walk_trigger_conflicts']==500000 and isinstance(s['walk_phase_hash'],int) and s['walk_work']<=250000000,'deterministic rescue contract')
                result[repeat][name]=row['solvers']
        environments[str(shard)]={'binary_and_checker_sha256':identity[0],'environment':identity[1]}
    out=summarize(result,baseline);out['shards']=environments;out['candidate_commit']=commit
    return out

def main():
    p=argparse.ArgumentParser()
    for name in ('manifest','baseline','directory','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--commit',required=True);a=p.parse_args()
    out=load(a.manifest,json.loads(a.baseline.read_text()),a.directory,a.commit)
    a.output.write_text(json.dumps(out,indent=2)+'\n')
    print(json.dumps({k:v for k,v in out.items() if k not in ('rescue_telemetry','solve_frequencies')},indent=2))
if __name__=='__main__':main()
