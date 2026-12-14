#!/usr/bin/env python3
"""M5 native-only diagnostic ablations. Frozen M4 solver; no tuning acceptance."""
import argparse,json,math,platform,sys,tempfile
from pathlib import Path
from types import SimpleNamespace
from x2026_hybrid_m4 import ROOT,SPEC,SEC,CHECK,CAP,pinned_rows,observation
from x_resolve import resolve,save,digest,require
from x_m4_policy import valid_record
from benchmark import git_commit

M=json.loads((ROOT/'x-m5-native-diagnostics.json').read_text())
DIAG=M['diagnostic_internal_seconds']
PROFILES=M['profiles']
SMALL=set(M['small_x_cases']);LARGE=set(M['large_compact_cases'])
ROWS=[r['gbd_hash'] for r in M['rows']]
BASE=SPEC['native_flags']+SPEC['scheduler_extra']

def plans(case):
    require(case in ROWS,'not an exposed pilot case')
    result=[dict(name='hybrid60',lane='hybrid',flags=['--experimental-x-hybrid'],seconds=SEC,scope='native_control')]
    if case in SMALL:
        for v in PROFILES:
            require(set(v['remove'])<=set(BASE),'unknown ablation token')
            flags=[x for x in BASE if x not in v['remove']]+v['add']
            if v['profile']:flags+=['--profile-core','--telemetry']
            result.append(dict(name=v['name'],lane='scheduler',flags=flags,seconds=DIAG,scope='x_diagnostic'))
    # Compact on every input is a structural contrast; GC thresholds only
    # on large Compact cases and the proof-heavy graph case.
    thresholds=M['compact_gc_thresholds'] if case in LARGE or case==ROWS[0] else [8192]
    for threshold in thresholds:
        result.append(dict(name='compact_gc'+str(threshold),lane='compact',
                           flags=['--experimental-x-compact','--x-compact-gc-clauses',str(threshold)],seconds=DIAG,scope='compact_diagnostic'))
    names=[p['name'] for p in result]
    require(len(names)==len(set(names)),'duplicate arms')
    return result

def validate_spec():
    require(M['source_commit']==SPEC['native_commit'] and M['rows']==SPEC['rows'],'frozen M4 source/input pins')
    require(SMALL.isdisjoint(LARGE) and SMALL|LARGE==set(ROWS) and len(ROWS)==8,'case partition')
    require(M['solver_seconds']==SEC==60 and DIAG==45 and M['checker_seconds']==CHECK==300 and M['memory_gib_per_process']==4 and M['output_file_cap_bytes']==CAP==2**31,'resource contract')
    require(M['seed']==1,'seed pin')
    rows,urls=pinned_rows()
    require([r['gbd_hash'] for r in rows]==ROWS and all(r['split'] in ('train','validation') for r in rows),'exposed identities only')
    for case in ROWS:plans(case)
    return rows,urls

def run(a):
    rows,urls=validate_spec();item=next(r for r in rows if r['gbd_hash']==a.case)
    require(git_commit(a.native_root)==M['source_commit'],'source commit')
    require(json.loads((a.native_root/'evidence/core-x-baseline.json').read_text())['flags']==SPEC['native_flags'],'baseline flags')
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    doc=dict(harness_commit=git_commit(Path.cwd()),native_commit=M['source_commit'],native_binary_sha256=digest(a.binary),
             identity=item,environment=dict(cpu=Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],
             platform=platform.platform(),solver_seconds=SEC,diagnostic_internal_seconds=DIAG,checker_seconds=CHECK,
             memory_gib_per_process=4,file_cap=CAP,seed=M['seed']),records={},final_data_accessed=False)
    save(out/'results.json',doc)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);resolved=resolve(item,urls[a.case],root)
        pin=next(r for r in M['rows'] if r['gbd_hash']==a.case)
        require(all(resolved[k]==v for k,v in pin.items()),'frozen input mismatch')
        doc['resolved']=resolved;cnf=root/'instance.cnf'
        order=plans(a.case)
        # Native control and diagnostic repeats remain paired on one runner.
        # Deterministic rotation counters systematic ordering across cases.
        shift=ROWS.index(a.case)%len(order);order=order[shift:]+order[:shift]
        if ROWS.index(a.case)%2:order.reverse()
        doc['order']=[p['name'] for p in order];save(out/'results.json',doc)
        for plan in order:
            with tempfile.TemporaryDirectory(dir=root) as w:
                work=Path(w)
                try:r=observation(a,plan['lane'],{},root,item,cnf,work,native_flags=plan['flags'],internal_seconds=plan['seconds'],seed=M['seed'])
                except Exception as exc:r=dict(result='ERROR',issue=type(exc).__name__+': '+str(exc),verified=False,eligible=False)
                r['plan']=plan
                doc['records'][plan['name']]=r;save(out/'results.json',doc)
                print(a.case,plan['name'],r['result'],r.get('elapsed'),'proof',r.get('proof_bytes'),'rss',r.get('peak_rss_kib'),
                      'group_sample',r.get('sampled_group_rss_kib'),'verified',r.get('verified'),'issue',r.get('issue'),flush=True)
    require(set(doc['records'])=={p['name'] for p in plans(a.case)},'missing observations')
    truths={r['result'] for r in doc['records'].values() if r.get('verified')}
    require(len(truths)<=1,'verified truth contradiction')
    require(valid_record(doc['records']['hybrid60'],SEC,CAP,CHECK,item['expected']),'native control failed')
    # Failed experimental arms are retained rather than preventing others.
    print('M5 case complete',a.case,flush=True)

def compact_stats(r):
    s=r.get('stats') or {}
    fields=('parse_seconds','solve_seconds','conflicts','decisions','propagations','restarts','learnt_clauses',
            'deleted_learnt_clauses','watch_visits','blocker_hits','binary_edges_scanned','binary_literals_removed',
            'deep_minimize_work','deep_minimize_removed','reach_minimize_work','reach_minimize_removed',
            'x_utility_reductions','walk_work','walk_attempts','walk_best_unsat','split_probe_work','split_probe_units',
            'compact_gc_cycles','compact_gc_literals','compact_minimized_literals','compact_parse_ns','compact_probe_ns',
            'compact_storage_bytes','compact_storage_stop','proof_budget_stop','profile_clock_switches','profile_ns')
    d={k:s[k] for k in fields if k in s}
    if s.get('conflicts',0)>0:d['proof_bytes_per_conflict']=r.get('proof_bytes',0)/s['conflicts']
    if s.get('solve_seconds',0)>0:
        d['conflicts_per_s']=s.get('conflicts',0)/s['solve_seconds']
        d['proof_bytes_per_s']=r.get('proof_bytes',0)/s['solve_seconds']
    return d

def summarize(r):
    return dict(result=r.get('result'),verified=r.get('verified'),eligible=r.get('eligible'),issue=r.get('issue'),
                elapsed=r.get('elapsed'),proof_bytes=r.get('proof_bytes'),verification_seconds=r.get('verification_seconds'),
                peak_rss_kib=r.get('peak_rss_kib'),sampled_group_rss_kib=r.get('sampled_group_rss_kib'),stats=compact_stats(r))

def aggregate(a):
    rows,_=validate_spec();allrows=[];issues=[];observations=0
    for item in rows:
        case=item['gbd_hash'];p=a.directory/case/'results.json'
        if not p.is_file():issues.append({'case':case,'issue':'missing artifact'});continue
        d=json.loads(p.read_text());pin=next(r for r in M['rows'] if r['gbd_hash']==case)
        require(d['identity']==item and d['native_commit']==M['source_commit'] and d['harness_commit']==git_commit(Path.cwd()) and not d['final_data_accessed'],'source/identity mismatch')
        require(all(d['resolved'][k]==v for k,v in pin.items()),'input mismatch')
        expected={p['name']:p for p in plans(case)}
        records=d['records'];require(set(records)==set(expected),'observation coverage')
        require(all(r['plan']==expected[n] for n,r in records.items()),'configuration mismatch')
        observations+=len(records)
        truths={r['result'] for r in records.values() if r.get('verified')}
        if len(truths)>1:issues.append({'case':case,'issue':'verified contradiction'})
        if not valid_record(records['hybrid60'],SEC,CAP,CHECK,item['expected']):issues.append({'case':case,'issue':'native control invalid'})
        arms={}
        for name,r in records.items():
            reference='profile45' if r['plan']['scope']=='x_diagnostic' else 'compact_gc8192' if r['plan']['scope']=='compact_diagnostic' else None
            arms[name]=summarize(r);arms[name]['valid']=valid_record(r,SEC,CAP,CHECK,item['expected'])
            arms[name]['reference']=reference
            if reference and reference!=name and reference in records:
                b=records[reference]
                # All deltas are diagnostic, not competitive speed claims.
                arms[name]['paired_loss']=bool(b.get('eligible') and not r.get('eligible'))
                if r.get('proof_bytes') is not None and b.get('proof_bytes') is not None:
                    arms[name]['proof_byte_delta']=r['proof_bytes']-b['proof_bytes']
                if r.get('eligible') and b.get('eligible') and r.get('elapsed') and b.get('elapsed'):
                    arms[name]['paired_verified_time_ratio']=r['elapsed']/b['elapsed']
        allrows.append(dict(identity=item,environment=d['environment'],arms=arms,records=records))
    out=dict(source_commit=M['source_commit'],observations=observations,expected_observations=sum(len(plans(c)) for c in ROWS),
             complete=len(allrows)==8 and not issues,shared_or_control_issues=issues,rows=allrows,
             diagnostic_only=True,final_data_accessed=False,promotion_authorized=False,general_sota_established=False)
    save(a.output,out)
    print(json.dumps({**{k:v for k,v in out.items() if k!='rows'},'case_summaries':[{'identity':r['identity'],'arms':r['arms']} for r in allrows]},indent=2))
    require(out['complete'],'incomplete M5 experiment evidence or failed shared/control gate')

def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    r=sub.add_parser('run');r.add_argument('--case',choices=ROWS,required=True)
    for k in ('binary','native-root','drat-trim','lrat-check','output'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True)
    a=p.parse_args();(run if a.command=='run' else aggregate)(a)
if __name__=='__main__':main()
