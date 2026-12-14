#!/usr/bin/env python3
"""M5.2 full-budget native trials; no competitor runs, no independent holdout."""
import argparse,json,math,platform,statistics,tempfile
from pathlib import Path
from x2026_hybrid_m4 import ROOT,SPEC,SEC,CHECK,CAP,pinned_rows,observation
from x_m5_native_diagnostics import summarize
from x_resolve import resolve,save,digest,require
from x_m4_policy import valid_record
from benchmark import git_commit

M=json.loads((ROOT/'x-m5-full-budget.json').read_text())
ROWS=[r['gbd_hash'] for r in M['rows']]
BASE=SPEC['native_flags']+SPEC['scheduler_extra']
ARMS=['control','retention','deep','combined']
SEEDS=M['seeds']

def route(resolved):
    # Same input-only estimator as the frozen C++ Hybrid dispatcher.
    e=M['route_estimator']
    size=e['variable_bytes']*resolved['variables']+e['clause_bytes']*resolved['clauses']+e['input_bytes_multiplier']*resolved['cnf_bytes']
    return 'compact' if size>=e['compact_threshold_bytes'] else 'x'

def plans(resolved,seed):
    require(seed in SEEDS,'seed pin')
    p=[dict(name='hybrid',lane='hybrid',flags=['--experimental-x-hybrid'],seed=seed)]
    if route(resolved)=='x':
        p.extend(dict(name=n,lane='scheduler',flags=BASE+M['arms'][n],seed=seed) for n in ARMS)
    return p

def validate_spec():
    require(M['source_commit']==SPEC['native_commit'] and M['rows']==SPEC['rows'],'frozen source/input pins')
    require(M['solver_seconds']==SEC==60 and M['checker_seconds']==CHECK==300 and M['memory_gib_per_process']==4 and M['output_file_cap_bytes']==CAP==2**31,'resource contract')
    require(SEEDS==[1,2,3] and set(M['arms'])==set(ARMS),'matrix pin')
    require(M['arms']=={'control':[],'retention':['--experimental-x-retention'],'deep':['--experimental-deep-minimize'],'combined':['--experimental-x-retention','--experimental-deep-minimize']},'ablation flags')
    require(M['route_estimator']=={'variable_bytes':128,'clause_bytes':112,'input_bytes_multiplier':2,'compact_threshold_bytes':1536*1024**2},'route estimator pin')
    rows,urls=pinned_rows()
    require([r['gbd_hash'] for r in rows]==ROWS and all(r['split'] in ('train','validation') for r in rows),'exposed identities only')
    return rows,urls

def run(a):
    rows,urls=validate_spec();item=next(r for r in rows if r['gbd_hash']==a.case)
    require(git_commit(a.native_root)==M['source_commit'],'source commit')
    require(json.loads((a.native_root/'evidence/core-x-baseline.json').read_text())['flags']==SPEC['native_flags'],'baseline flags')
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    doc=dict(harness_commit=git_commit(Path.cwd()),native_commit=M['source_commit'],native_binary_sha256=digest(a.binary),
             identity=item,environment=dict(cpu=Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],
             platform=platform.platform(),solver_seconds=SEC,checker_seconds=CHECK,memory_gib_per_process=4,file_cap=CAP),
             checker_sha256={'drat':digest(a.drat_trim),'lrat':digest(a.lrat_check)},trials={},final_data_accessed=False)
    save(out/'results.json',doc)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);resolved=resolve(item,urls[a.case],root)
        pin=next(r for r in M['rows'] if r['gbd_hash']==a.case)
        require(all(resolved[k]==v for k,v in pin.items()),'frozen input mismatch')
        doc['resolved']=resolved;doc['route']=route(resolved);cnf=root/'instance.cnf'
        for seed in SEEDS:
            order=plans(resolved,seed);shift=(ROWS.index(a.case)+seed-1)%len(order)
            order=order[shift:]+order[:shift]
            if (ROWS.index(a.case)+seed)%2:order.reverse()
            trial=dict(order=[p['name'] for p in order],records={})
            doc['trials'][str(seed)]=trial;save(out/'results.json',doc)
            for plan in order:
                with tempfile.TemporaryDirectory(dir=root) as w:
                    try:
                        r=observation(a,plan['lane'],{},root,item,cnf,Path(w),native_flags=plan['flags'],internal_seconds=SEC,seed=seed)
                    except Exception as exc:r=dict(result='ERROR',issue=type(exc).__name__+': '+str(exc),verified=False,eligible=False)
                    r['plan']=plan
                    stats=r.get('stats') or {}
                    if plan['name']=='hybrid' and stats and stats.get('hybrid_route')!=(2 if doc['route']=='compact' else 1):
                        r.update(issue='route estimator mismatch',eligible=False)
                    trial['records'][plan['name']]=r;save(out/'results.json',doc)
                    print(a.case,seed,plan['name'],r['result'],r.get('elapsed'),'proof',r.get('proof_bytes'),'rss',r.get('peak_rss_kib'),'verified',r.get('verified'),'issue',r.get('issue'),flush=True)
    require(set(doc['trials'])==set(map(str,SEEDS)),'seed coverage')
    for seed,trial in doc['trials'].items():
        rec=trial['records']
        require(set(rec)=={p['name'] for p in plans(doc['resolved'],int(seed))},'record coverage')
        truths={r['result'] for r in rec.values() if r.get('verified')}
        require(len(truths)<=1,'verified truth contradiction')
        for n in ('hybrid','control'):
            if n in rec:require(valid_record(rec[n],SEC,CAP,CHECK,item['expected']),'native control failed: '+n)

def pair_metrics(pairs):
    """Pairs contain same runner, input and seed; compact records are shared."""
    results={};controls={}
    for name in ARMS:
        solved=base_solved=errors=0;par2=base_par2=0.;losses=[];gains=[];rss_violations=[];ratios=[];proof_ratios=[]
        for p in pairs:
            b=p['records'].get('control',p['records']['hybrid'])
            h=p['records']['hybrid'];r=p['records'].get(name,h)
            expected=p['identity']['expected'];key=[p['identity']['gbd_hash'],p['seed']]
            ok=valid_record(r,SEC,CAP,CHECK,expected);bok=valid_record(b,SEC,CAP,CHECK,expected)
            hit=bool(ok and r.get('eligible'));basehit=bool(bok and b.get('eligible'))
            hybrid_hit=bool(valid_record(h,SEC,CAP,CHECK,expected) and h.get('eligible'))
            solved+=hit;base_solved+=basehit;errors+=not ok
            par2+=r['elapsed'] if hit else 2*SEC;base_par2+=b['elapsed'] if basehit else 2*SEC
            if (basehit or hybrid_hit) and not hit:losses.append(key)
            if hit and not basehit and not hybrid_hit:gains.append(key)
            if hit and basehit and p['route']=='x':
                ratios.append(r['elapsed']/b['elapsed'])
                br=b.get('peak_rss_kib');rr=r.get('peak_rss_kib')
                if not isinstance(br,int) or not isinstance(rr,int) or br<=0 or rr<=0 or rr>br*M['selection']['maximum_matched_solved_rss_ratio']+M['selection']['matched_solved_rss_slack_kib']:
                    rss_violations.append(key)
                if b.get('proof_bytes',0)>0 and r['result']=='UNSAT':proof_ratios.append(r['proof_bytes']/b['proof_bytes'])
        med=statistics.median(ratios) if ratios else None
        speedup=(1/med if med and med>0 else None)
        sufficient=bool(gains or (speedup is not None and speedup>=M['selection']['minimum_paired_solved_median_speedup']))
        results[name]=dict(solved=solved,paired_control_solved=base_solved,errors=errors,par2=par2/len(pairs),control_par2=base_par2/len(pairs),
                           paired_losses=losses,new_solves=gains,rss_violations=rss_violations,matched_x_solved_pairs=len(ratios),
                           median_matched_x_speedup=speedup,median_matched_x_proof_ratio=statistics.median(proof_ratios) if proof_ratios else None,
                           screening_passed=bool(name!='control' and not errors and not losses and not rss_violations and par2<=base_par2*M['selection']['maximum_par2_ratio'] and sufficient))
    return results

def aggregate(a):
    rows,_=validate_spec();pairs=[];issues=[];observations=0;docs=[]
    for item in rows:
        case=item['gbd_hash'];path=a.directory/case/'results.json'
        if not path.is_file():issues.append([case,'missing artifact']);continue
        d=json.loads(path.read_text());pin=next(r for r in M['rows'] if r['gbd_hash']==case)
        require(d['identity']==item and d['native_commit']==M['source_commit'] and d['harness_commit']==git_commit(Path.cwd()) and not d['final_data_accessed'],'source/identity mismatch')
        require(all(d['resolved'][k]==v for k,v in pin.items()) and d['route']==route(d['resolved']),'input/route mismatch')
        e=d['environment'];require(e['solver_seconds']==SEC and e['checker_seconds']==CHECK and e['memory_gib_per_process']==4 and e['file_cap']==CAP,'resource mismatch')
        require(set(d['trials'])==set(map(str,SEEDS)),'seed coverage')
        docs.append(d)
        for seed in SEEDS:
            rec=d['trials'][str(seed)]['records'];expected={p['name']:p for p in plans(d['resolved'],seed)}
            require(set(rec)==set(expected) and all(rec[n]['plan']==expected[n] for n in rec),'configuration/coverage mismatch')
            observations+=len(rec)
            truths={r['result'] for r in rec.values() if r.get('verified')}
            if len(truths)>1:issues.append([case,seed,'verified contradiction'])
            for n in ('hybrid','control'):
                if n in rec and not valid_record(rec[n],SEC,CAP,CHECK,item['expected']):issues.append([case,seed,'invalid '+n])
            pairs.append(dict(identity=item,seed=seed,route=d['route'],records=rec))
    complete=len(pairs)==len(ROWS)*len(SEEDS) and not issues
    metrics=pair_metrics(pairs) if pairs else {}
    eligible=[n for n in metrics if metrics[n]['screening_passed']] if complete else []
    ranked=sorted(eligible,key=lambda n:(-metrics[n]['solved'],metrics[n]['par2'],-(metrics[n]['median_matched_x_speedup'] or 0),n))
    out=dict(source_commit=M['source_commit'],source_phase1_artifact=M['phase1_artifact'],complete=complete,issues=issues,actual_observations=observations,
             pair_count=len(pairs),shared_compact_pairs=sum(p['route']=='compact' for p in pairs),metrics=metrics,
             screening_candidate=ranked[0] if ranked else None,screening_only=True,promotion_authorized=False,final_data_accessed=False,
             general_sota_established=False,cases=docs)
    save(a.output,out)
    print(json.dumps({**{k:v for k,v in out.items() if k!='cases'},'trials':[{'identity':p['identity'],'seed':p['seed'],'route':p['route'],'arms':{n:summarize(r) for n,r in p['records'].items()}} for p in pairs]},indent=2))
    require(complete,'incomplete or invalid native controls/shared evidence')

def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    r=sub.add_parser('run');r.add_argument('--case',choices=ROWS,required=True)
    for k in ('binary','native-root','drat-trim','lrat-check','output'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True)
    a=p.parse_args();(run if a.command=='run' else aggregate)(a)
if __name__=='__main__':main()
