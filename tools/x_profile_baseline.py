#!/usr/bin/env python3
"""Frozen Hybrid baseline only: deadline audit and exclusive phase diagnostics.
Not a promotion gate, not a new search policy, never a final-holdout reader.
"""
import argparse,json,math,platform,statistics,subprocess,tempfile
from pathlib import Path
from types import SimpleNamespace
import benchmark
import x_native_exact_gate as exact
from x2026_hybrid_m4 import ROOT,SPEC,SEC,CHECK,CAP,pinned_rows,observation
from x_m4_policy import valid_record
from x_resolve import resolve,save,digest,require

BASE='0c5132e84f7727d60fce3035abbdc80aaf782bd0'
PHASES={'setup','propagation','analysis','backtrack','reduction','compaction','branch','insert','proof','inprocessing','heuristics','other','finalization'}
ARMS=('deadline','unprofiled','profiled')
def historical():return exact.historical()
def identity(item):return item.get('name',item.get('gbd_hash'))
def source_pin():
    # No solver search implementation changes are allowed in this campaign.
    changed=subprocess.check_output(['git','diff','--name-only',BASE,'HEAD','--','src','include','CMakeLists.txt'],text=True).splitlines()
    require(changed==['src/main.cpp'],'only diagnostic CLI may differ from qualified source')
    return benchmark.git_commit(Path.cwd())
def prepare(a):exact.prepare(a)
def trace(a):
    exact.BASE=BASE
    require(source_pin()==a.commit,'baseline source pin')
    exact.trace(a)
def inspect(r,arm,item):
    limit=SEC if arm=='deadline' else 20
    require(valid_record(r,limit,CAP,CHECK,item['expected'].lower()),f'{identity(item)} {arm}: invalid record {r.get("issue")}')
    st=r.get('stats',{})
    if r['result']=='TIMEOUT':
        require(not r['verified'] and not r['eligible'],'timeout credit')
        return dict(available=False,reason='supervisor timeout')
    require(r['telemetry_state']=='complete' and st['result']==r['result'],'completed telemetry')
    require(st['proof_bytes']==r['proof_bytes'],'proof accounting')
    route=st['hybrid_route'];require(route in (1,2) and st['compact_path']==int(route==2),'route identity')
    phases=st['profile_ns'];require(set(phases)==PHASES,'phase schema')
    require(all(type(v) is int and v>=0 for v in phases.values()),'phase values')
    if arm!='profiled' or route==2:
        require(not any(phases.values()) and not st['profile_clock_switches'],'unexpected profiler activity')
        return dict(available=False,reason='instrumentation disabled' if arm!='profiled' else 'Compact lane not instrumented',route=route)
    total=sum(phases.values());elapsed=st['solve_seconds']
    require(math.isfinite(elapsed) and elapsed>0 and total>0 and st['profile_clock_switches']>0,'profile coverage')
    # Proof-cap early exit may stop before the last profile switch. It is
    # kept separately instead of fabricating a normalized full profile.
    if abs(total/1e9-elapsed)>max(.02,.01*elapsed):
        require(st.get('proof_budget_stop')==1,'exclusive clock accounting')
        return dict(available=False,reason='proof-cap exit with incomplete phase accounting',route=route)
    return dict(available=True,route=route,total_ns=total,phase_pct={k:100*v/total for k,v in phases.items()})
def run(a):
    require(source_pin()==a.commit,'source pin')
    out=a.output;out.mkdir(parents=True,exist_ok=False)
    doc=dict(kind='baseline-diagnostic',qualified_source=BASE,harness_commit=a.commit,binary_sha256=digest(a.candidate),
        checker_sha256={'drat':digest(a.drat_trim),'lrat':digest(a.lrat_check)},
        environment={'platform':platform.platform(),'cpu':Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],
        'deadline':SEC,'diagnostic_internal':8,'diagnostic_outer':20,'checker':CHECK,'memory_gib':4,'proof_cap':CAP,'seed':1},
        final_data_accessed=False,rows=[])
    save(out/'results.json',doc)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        if a.suite=='retention':
            items,_,_=historical();selected=items[a.shard::6];urls={}
        else:
            items,urls=pinned_rows();selected=[next(r for r in items if r['gbd_hash']==a.case)]
        for item in selected:
            if a.suite=='retention':
                cnf=(a.cache/item['path']).resolve(strict=True)
                require(digest(cnf)==item['sha256'],'historical CNF pin')
                resolved={'sha256':item['sha256']}
            else:
                resolved=resolve(item,urls[a.case],root)
                p=next(r for r in SPEC['rows'] if r['gbd_hash']==a.case)
                require(all(resolved[k]==v for k,v in p.items()),'frozen pilot pin')
                cnf=root/'instance.cnf'
            order=list(ARMS)
            if items.index(item)%2:order.reverse()
            row=dict(identity=item,resolved=resolved,order=order,records={},profiles={},errors=[])
            doc['rows'].append(row)
            for arm in order:
                with tempfile.TemporaryDirectory(dir=root) as w:
                    try:
                        args=SimpleNamespace(binary=a.candidate,drat_trim=a.drat_trim,lrat_check=a.lrat_check)
                        r=observation(args,'hybrid',{},root,{'expected':item['expected'].lower()},cnf,Path(w),
                            profile=arm=='profiled',diagnostic=arm!='deadline')
                        row['records'][arm]=r
                        row['profiles'][arm]=inspect(r,arm,item)
                    except Exception as exc:
                        row['errors'].append({'arm':arm,'error':type(exc).__name__+': '+str(exc)})
                    save(out/'results.json',doc)
                r=row['records'].get(arm,{})
                p=row['profiles'].get(arm,{})
                print('BASELINE_OBSERVATION '+json.dumps({'case':identity(item),'arm':arm,'result':r.get('result'),
                    'elapsed':r.get('elapsed'),'route':r.get('stats',{}).get('hybrid_route'),'telemetry':r.get('telemetry_state'),
                    'profile':p,'error':row['errors'][-1] if row['errors'] and row['errors'][-1]['arm']==arm else None}),flush=True)
            truths={r['result'] for r in row['records'].values() if r.get('verified')}
            require(len(truths)<=1,'verified cross-arm contradiction')
    require(not any(r['errors'] for r in doc['rows']),'diagnostic observation failure')
def aggregate(a):
    require(source_pin()==a.commit,'source pin')
    h,required,_=historical();p,_=pinned_rows()
    all_rows=[];errors=[]
    for kind,keys in [('retention',[str(i) for i in range(6)]),('pilot',[r['gbd_hash'] for r in p])]:
        for key in keys:
            d=json.loads((a.directory/(kind+'-'+key)/'results.json').read_text())
            require(d['qualified_source']==BASE and d['harness_commit']==a.commit and not d['final_data_accessed'],'source/holdout pin')
            env=d['environment'];require((env['deadline'],env['diagnostic_internal'],env['diagnostic_outer'],env['checker'],env['memory_gib'],env['proof_cap'],env['seed'])==(SEC,8,20,CHECK,4,CAP,1),'resource pin')
            expected=h[int(key)::6] if kind=='retention' else [next(x for x in p if x['gbd_hash']==key)]
            require([r['identity'] for r in d['rows']]==expected,'exact profile coverage')
            for row in d['rows']:
                if kind=='retention':require(row['resolved']['sha256']==row['identity']['sha256'],'historical hash')
                else:
                    pin=next(r for r in SPEC['rows'] if r['gbd_hash']==key)
                    require(all(row['resolved'][k]==v for k,v in pin.items()),'pilot hash')
                if set(row['records'])!=set(ARMS) or row['errors']:errors.append({'case':identity(row['identity']),'errors':row['errors']})
                else:
                    for arm in ARMS:
                        try:require(inspect(row['records'][arm],arm,row['identity'])==row['profiles'][arm],'derived profile mismatch')
                        except Exception as exc:errors.append({'case':identity(row['identity']),'arm':arm,'error':str(exc)})
                truths={r['result'] for r in row['records'].values() if r.get('verified')}
                if len(truths)>1:errors.append({'case':identity(row['identity']),'error':'verified cross-arm contradiction'})
                row['suite']=kind;all_rows.append(row)
    trace_doc=json.loads((a.directory/'exact-trace'/'trace.json').read_text())
    require(trace_doc['baseline_commit']==BASE and trace_doc['candidate_commit']==a.commit and trace_doc['passed'] and trace_doc['trace_pairs']==296,'exact unprofiled trace evidence')
    expected_trace={(i,m,s) for i in range(84) for m in (('hybrid','fast','cache','dynamic','rank') if i<12 or i>=80 else ('hybrid',)) for s in (1,2)}
    require({(x['case'],x['mode'],x['seed']) for x in trace_doc['rows']}==expected_trace and len(trace_doc['rows'])==len(expected_trace),'trace matrix')
    def summarize(rows):
        deadline=[r['records'].get('deadline',{}) for r in rows]
        return dict(pairs=len(rows),solved=sum(r.get('eligible',False) for r in deadline),
            par2=sum(r['elapsed'] if r.get('eligible') else 2*SEC for r in deadline)/len(rows),
            timeouts=sum(r.get('result')=='TIMEOUT' for r in deadline),
            timeout_incomplete_telemetry=sum(r.get('result')=='TIMEOUT' and r.get('telemetry_state')!='complete' for r in deadline))
    def phase_summary(rows):
        chosen=[r for r in rows if r['profiles'].get('profiled',{}).get('available')]
        if not chosen:return dict(count=0)
        phase={k:sum(r['records']['profiled']['stats']['profile_ns'][k] for r in chosen) for k in PHASES}
        total=sum(phase.values())
        return dict(count=len(chosen),weighted_phase_pct={k:100*v/total for k,v in sorted(phase.items(),key=lambda x:-x[1])},
            median_case_phase_pct={k:statistics.median(r['profiles']['profiled']['phase_pct'][k] for r in chosen) for k in sorted(PHASES)})
    losses=sorted(required-{identity(r['identity']) for r in all_rows if r['records'].get('deadline',{}).get('eligible')})
    unavailable=[{'case':identity(r['identity']),**r['profiles'].get('profiled',{'available':False,'reason':'missing record'})} for r in all_rows if not r['profiles'].get('profiled',{}).get('available')]
    result=dict(kind='qualified-source-baseline-diagnostic',qualified_source=BASE,harness_commit=a.commit,final_data_accessed=False,
        historical=summarize([r for r in all_rows if r['suite']=='retention']),pilot=summarize([r for r in all_rows if r['suite']=='pilot']),
        required_losses=losses,errors=errors,exact_trace_pairs=296,profile_all=phase_summary(all_rows),
        profile_unsolved=phase_summary([r for r in all_rows if not r['records'].get('deadline',{}).get('eligible')]),
        profile_solved=phase_summary([r for r in all_rows if r['records'].get('deadline',{}).get('eligible')]),
        unavailable=unavailable,profiled_cases_not_a_performance_gate=True,promotion_authorized=False)
    require(len(all_rows)==38,'full 38-case matrix')
    require(len({identity(r['identity']) for r in all_rows})==38,'unique identities')
    result['passed']=not(errors or losses) and result['profile_all']['count']>0
    save(a.output,{**result,'rows':all_rows})
    print(json.dumps(result,indent=2),flush=True)
    require(result['passed'],'baseline diagnostic failed; investigate')
def main():
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='command',required=True)
    q=sub.add_parser('prepare');q.add_argument('--shard',type=int,choices=range(6),required=True);q.add_argument('--manifest',type=Path,required=True)
    for name in ('trace','run'):
        r=sub.add_parser(name);r.add_argument('--commit',required=True)
        for k in ('candidate','drat-trim','lrat-check','output'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
        if name=='trace':
            for k in ('control','control-root'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
        else:
            r.add_argument('--suite',choices=['retention','pilot'],required=True);r.add_argument('--shard',type=int,choices=range(6));r.add_argument('--case');r.add_argument('--cache',type=lambda x:Path(x).resolve())
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True);g.add_argument('--commit',required=True)
    a=parser.parse_args();{'prepare':prepare,'trace':trace,'run':run,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
