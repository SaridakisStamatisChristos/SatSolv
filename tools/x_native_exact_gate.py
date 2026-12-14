#!/usr/bin/env python3
"""Exact-core research gate: same native search policy, independently certified pairs."""
import argparse,json,math,platform,random,statistics,tempfile
from pathlib import Path
from types import SimpleNamespace
import benchmark
from x2026_hybrid_m4 import ROOT,SPEC,SEC,CHECK,CAP,pinned_rows,observation
from x_confirm import contract
from x_resolve import resolve,save,digest,require
from x_m4_policy import valid_record
from exhaustive_check import truth
from x_compact_check import pigeon
from proof_formats import verify_native_unsat

BASE='0c5132e84f7727d60fce3035abbdc80aaf782bd0'
FLAGS=['--experimental-x-hybrid']
TIME_KEYS={'parse_seconds','solve_seconds','compact_parse_ns','compact_probe_ns','profile_ns'}
COMPONENT_KEYS={'component_attempts','component_scan_work','component_search_work','component_trials','component_cache_hits','component_models','component_lemmas','component_conditional_lemmas','component_proof_records'}
def outcomes(st):return st.get('component_models',0)+st.get('component_lemmas',0)
def structural_budget(st):
    return (0<=outcomes(st)<=st.get('component_attempts',0)<=12 and
            0<=st.get('component_scan_work',0)<=12*262144 and
            0<=st.get('component_search_work',0)<=12*131072 and
            0<=st.get('component_cache_hits',0)<=st.get('component_trials',0)<=12*128 and
            0<=st.get('component_conditional_lemmas',0)<=st.get('component_lemmas',0) and
            0<=st.get('component_proof_records',0)<=12*1023 and
            (st.get('hybrid_route')!=2 or not any(st.get(k,0) for k in COMPONENT_KEYS)))
def historical():
    return contract(SimpleNamespace(manifest=ROOT/'competition_manifest.json',baseline=ROOT.parent/'evidence/core-v19-baseline.json',x_baseline=ROOT.parent/'evidence/core-x-baseline.json'))
def prepare(a):
    rows,_,_=historical();items=rows[a.shard::6]
    require(not a.manifest.exists(),'overwrite')
    a.manifest.write_text(json.dumps({'count':len(items),'instances':items}))

def paired(a,item,cnf,index,root):
    cnf=cnf.resolve(strict=True);require(cnf.is_file(),'absolute CNF path')
    expected=item['expected'].lower()
    order=['control','candidate'] if index%2==0 else ['candidate','control']
    rec={}
    for n in order:
        args=SimpleNamespace(binary=a.control if n=='control' else a.candidate,drat_trim=a.drat_trim,lrat_check=a.lrat_check)
        with tempfile.TemporaryDirectory(dir=root) as w:
            try:r=observation(args,'hybrid',{},root,{'expected':expected},cnf,Path(w))
            except Exception as exc:r=dict(result='ERROR',issue=type(exc).__name__+': '+str(exc),eligible=False,verified=False)
            rec[n]=r
            print(item.get('name',item.get('gbd_hash')),n,r['result'],r.get('elapsed'),'proof',r.get('proof_bytes'),'rss',r.get('peak_rss_kib'),'verified',r.get('verified'),'issue',r.get('issue'),flush=True)
    return dict(identity=item,order=order,records=rec)

def pin(a):
    require(benchmark.git_commit(a.control_root)==BASE,'reference source pin')
    require(benchmark.git_commit(Path.cwd())==a.commit,'candidate source pin')
    return dict(baseline_commit=BASE,candidate_commit=a.commit,
                binary_sha256={'control':digest(a.control),'candidate':digest(a.candidate)},
                checkers={'drat':digest(a.drat_trim),'lrat':digest(a.lrat_check)},
                environment=dict(cpu=Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],
                platform=platform.platform(),solver_seconds=SEC,checker_seconds=CHECK,memory_gib_per_process=4,file_cap=CAP,seed=1),flags=FLAGS,final_data_accessed=False)
def run(a):
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    doc={**pin(a),'rows':[]};save(out/'results.json',doc)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        if a.suite=='retention':
            items,_,_=historical()
            for i,item in enumerate(items[a.shard::6]):
                cnf=(a.cache/item['path']).resolve(strict=True)
                require(digest(cnf)==item['sha256'],'historical CNF digest')
                row=paired(a,item,cnf,i+a.shard,root);row['resolved_sha256']=digest(cnf)
                doc['rows'].append(row);save(out/'results.json',doc)
        else:
            items,urls=pinned_rows();item=next(r for r in items if r['gbd_hash']==a.case)
            resolved=resolve(item,urls[a.case],root)
            p=next(r for r in SPEC['rows'] if r['gbd_hash']==a.case)
            require(all(resolved[k]==v for k,v in p.items()),'frozen pilot input')
            row=paired(a,item,root/'instance.cnf',items.index(item),root);row['resolved']=resolved
            doc['rows'].append(row);save(out/'results.json',doc)

def trace(a):
    p=pin(a);rows=[];rng=random.Random(0x45584143)
    inputs=[]
    for i in range(80):
        n=rng.randrange(3,10)
        cs=[[rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),3)] for _ in range(rng.randrange(12,60))]
        inputs.append((n,cs,truth(n,cs)))
    for holes in (3,4,5,6):
        n,cs=pigeon(holes+1);inputs.append((n,cs,False))
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'input.cnf'
        for i,(n,cs,sat) in enumerate(inputs):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            modes=[('hybrid',FLAGS)]
            if i<12 or i>=80:
                probe=['--no-congruence','--experimental-split-probe','--split-probe-start','1','--split-probe-budget','10000']
                modes.extend([('fast',probe+['--experimental-fast-bcp']),('cache',probe+['--experimental-literal-cache'])])
                minimize=['--no-congruence','--experimental-fast-core','--experimental-literal-cache',
                          '--experimental-deep-minimize','--experimental-binary-minimize',
                          '--experimental-reach-minimize','--reach-minimize-start','0']
                modes.extend([('dynamic',minimize+['--experimental-dynamic-lbd','--experimental-recent-use']),
                              ('rank',minimize+['--experimental-rank-lbd','--experimental-reason-bump'])])
            for mode,flags in modes:
              for seed in (1,2):
                observations=[]
                for name,binary in [('control',a.control),('candidate',a.candidate)]:
                    proof=root/(name+'.proof');stats=root/(name+'.json')
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    r=benchmark.run_cmd([str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--seed',str(seed),*flags],30,4*1024**3)
                    require(not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),'trace truth/exit mismatch')
                    st=json.loads(stats.read_text())
                    if sat:ok,_=benchmark.verify_sat(Path(__file__).parent/'check_model.py',cnf,r['stdout'],root)
                    else:ok,_=verify_native_unsat(a.drat_trim,a.lrat_check,cnf,proof,30,st,st.get('hybrid_route')==1)
                    require(ok,'independent trace certificate')
                    require(structural_budget(st),'component budget')
                    if name=='candidate':require(COMPONENT_KEYS<=st.keys(),'missing component telemetry')
                    if name=='control' or mode!='hybrid':require(not any(st.get(k,0) for k in COMPONENT_KEYS),'disabled component lane')
                    observations.append(dict(stdout=r['stdout'],proof_sha256=digest(proof) if proof.exists() else None,
                                            counters={k:v for k,v in st.items() if k not in TIME_KEYS|COMPONENT_KEYS},
                                            component_outcomes=outcomes(st)))
                exact=not observations[1]['component_outcomes']
                if exact:
                    require(observations[0]==observations[1],f'deterministic trace mismatch case {i}, mode {mode}, seed {seed}')
                rows.append(dict(case=i,mode=mode,seed=seed,truth='SAT' if sat else 'UNSAT',exact=exact,
                                 control=observations[0],candidate=observations[1]))
        # Structured diagnostics are outside the performance corpora. An
        # independent SAT witness/proof is required for every execution.
        structural=[]
        rng2=random.Random(0x53455041)
        for i in range(24):
            guarded=bool(i%2);n=49 if guarded else 48;cs=[];sat=i<12
            # Six disjoint blocks or two guarded sets of three blocks.
            # Both guard polarities of an UNSAT case activate a separately
            # truth-oracle-checked core; neither is an input unit.
            for off in range(0,48,8):
                if not sat and (off==0 or guarded and off==24):
                    while True:
                        c=[[rng2.choice((-1,1))*v for v in rng2.sample(range(1,9),3)] for _ in range(48)]
                        if not truth(8,c):break
                else:
                    c=[]
                    for _ in range(24):
                        row=[rng2.choice((-1,1))*v for v in rng2.sample(range(1,9),3)]
                        if all(l<0 for l in row):row[0]=-row[0]
                        c.append(row)
                for row in c:
                    mapped=[(1 if l>0 else -1)*(abs(l)+off) for l in row]
                    if guarded:mapped.append(49 if off<24 else -49)
                    cs.append(mapped)
            # Signed variable permutation preserves the known truth and
            # tests labels, polarities and deterministic tie handling.
            perm=list(range(1,n+1));rng2.shuffle(perm)
            signs=[rng2.choice((-1,1)) for _ in perm]
            cs=[[(1 if l>0 else -1)*signs[abs(l)-1]*perm[abs(l)-1] for l in c] for c in cs]
            rng2.shuffle(cs)
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            for seed in (1,2):
                counts=[]
                for name,binary in [('control',a.control),('candidate',a.candidate)]:
                    proof=root/(name+'.proof');stats=root/(name+'.json')
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    r=benchmark.run_cmd([str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--seed',str(seed),*FLAGS],30,4*1024**3)
                    require(not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),'structured truth/exit mismatch')
                    st=json.loads(stats.read_text())
                    if sat:ok,_=benchmark.verify_sat(Path(__file__).parent/'check_model.py',cnf,r['stdout'],root)
                    else:ok,_=verify_native_unsat(a.drat_trim,a.lrat_check,cnf,proof,30,st,st.get('hybrid_route')==1)
                    require(ok and structural_budget(st),'structured certificate/budget')
                    if name=='candidate':require(COMPONENT_KEYS<=st.keys(),'missing structural telemetry')
                    else:require(not any(st.get(k,0) for k in COMPONENT_KEYS),'control structural leakage')
                    counts.append({k:st.get(k,0) for k in COMPONENT_KEYS}|{'conflicts':st['conflicts'],'decisions':st['decisions'],'propagations':st['propagations']})
                structural.append(dict(case=i,seed=seed,truth='SAT' if sat else 'UNSAT',control=counts[0],candidate=counts[1]))
    require(len(rows)==296,'trace coverage')
    require(len(structural)==48 and any(x['candidate']['component_models'] for x in structural if x['truth']=='SAT') and any(x['candidate']['component_lemmas'] for x in structural if x['truth']=='UNSAT') and any(x['candidate']['component_conditional_lemmas'] for x in structural if x['case']%2 and x['truth']=='UNSAT'),'active SAT and UNSAT component coverage')
    save(a.output,{**p,'trace_pairs':len(rows),'rows':rows,'structural':structural,'exact_pairs':sum(x['exact'] for x in rows),'passed':True})
    print('PASS independently certified trace pairs',len(rows),'structured pairs',len(structural),flush=True)

def analyze(rows,required,kind):
    errors=[];loss=[];gain=[];rss=[];contradictions=[];metrics={n:dict(solved=0,par2=0.) for n in ('control','candidate')};solved_names=set();ratios=[]
    for p in rows:
        item=p['identity'];key=item.get('name',item.get('gbd_hash'));exp=item['expected'].lower();rs=p['records'];hits={}
        truths={r['result'] for r in rs.values() if r.get('verified')}
        if len(truths)>1:contradictions.append(key)
        for n,r in rs.items():
            ok=valid_record(r,SEC,CAP,CHECK,exp)
            if n=='candidate' and r.get('stats'):
                ok=ok and COMPONENT_KEYS<=r['stats'].keys() and structural_budget(r['stats'])
            if not ok:errors.append([key,n,r.get('issue') or 'invalid record'])
            hit=bool(ok and r.get('eligible'));hits[n]=hit
            metrics[n]['solved']+=hit;metrics[n]['par2']+=r['elapsed'] if hit else 2*SEC
        if hits['candidate']:solved_names.add(key)
        if hits['control'] and not hits['candidate']:loss.append(key)
        if hits['candidate'] and not hits['control']:gain.append(key)
        if all(hits.values()):
            b,c=rs['control'],rs['candidate'];ratios.append(b['elapsed']/c['elapsed'])
            if c.get('peak_rss_kib',0)>1.10*b.get('peak_rss_kib',0)+65536 or not min(b.get('peak_rss_kib',0),c.get('peak_rss_kib',0)):rss.append(key)
    for m in metrics.values():m['par2']/=len(rows)
    required_losses=sorted(required-solved_names)
    # Strict no-loss criterion; 3% timing tolerance only for measurement noise.
    passed=not(errors or loss or rss or contradictions or required_losses) and metrics['candidate']['par2']<=1.03*metrics['control']['par2']
    return dict(suite=kind,pairs=len(rows),metrics=metrics,paired_losses=loss,new_solves=gain,required_losses=required_losses,rss_violations=rss,errors=errors,contradictions=contradictions,
                median_paired_solved_speedup=statistics.median(ratios) if ratios else None,
                matched_speedup_range=[min(ratios),max(ratios)] if ratios else None,passed=passed)

def aggregate(a):
    require(benchmark.git_commit(Path.cwd())==a.commit,'harness pin')
    items,required,_=historical();pitems,_=pinned_rows();suites={'retention':[],'pilot':[]};all_docs=[]
    trace=json.loads((a.directory/'exact-trace'/'trace.json').read_text())
    require(trace['baseline_commit']==BASE and trace['candidate_commit']==a.commit and trace['passed'] and trace['trace_pairs']==296,'trace evidence')
    require(len(trace['structural'])==48 and {(x['case'],x['seed'],x['truth']) for x in trace['structural']}=={(i,s,'SAT' if i<12 else 'UNSAT') for i in range(24) for s in (1,2)} and any(x['candidate']['component_models'] for x in trace['structural'] if x['truth']=='SAT') and any(x['candidate']['component_lemmas'] for x in trace['structural'] if x['truth']=='UNSAT') and any(x['candidate']['component_conditional_lemmas'] for x in trace['structural'] if x['case']%2 and x['truth']=='UNSAT'),'active structural coverage')
    require(all(x['exact'] for x in trace['rows'] if x['mode']!='hybrid' or not x['candidate']['component_outcomes']),'unchanged trace coverage')
    expected_trace={(i,m,s) for i in range(84) for m in (('hybrid','fast','cache','dynamic','rank') if i<12 or i>=80 else ('hybrid',)) for s in (1,2)}
    require({(x['case'],x['mode'],x['seed']) for x in trace['rows']}==expected_trace and len(trace['rows'])==len(expected_trace),'trace matrix')
    for kind,keys in [('retention',[str(i) for i in range(6)]),('pilot',[x['gbd_hash'] for x in pitems])]:
        for key in keys:
            d=json.loads((a.directory/(kind+'-'+key)/'results.json').read_text());all_docs.append(d)
            require(d['baseline_commit']==BASE and d['candidate_commit']==a.commit and not d['final_data_accessed'] and d['flags']==FLAGS,'source/flags pin')
            env=d['environment'];require((env['solver_seconds'],env['checker_seconds'],env['memory_gib_per_process'],env['file_cap'],env['seed'])==(SEC,CHECK,4,CAP,1),'resource pin')
            expected=items[int(key)::6] if kind=='retention' else [next(x for x in pitems if x['gbd_hash']==key)]
            require([p['identity'] for p in d['rows']]==expected,'exact pair coverage')
            for p in d['rows']:
                require(set(p['records'])=={'control','candidate'},'arm coverage')
                if kind=='retention':require(p['resolved_sha256']==p['identity']['sha256'],'historical pin')
                else:
                    pinrow=next(r for r in SPEC['rows'] if r['gbd_hash']==key)
                    require(all(p['resolved'][k]==v for k,v in pinrow.items()),'pilot pin')
            suites[kind]+=d['rows']
    require(len(suites['retention'])==30 and len(suites['pilot'])==8,'full coverage')
    result={'baseline_commit':BASE,'candidate_commit':a.commit,'trace_pairs':trace['trace_pairs'],'retention':analyze(suites['retention'],required,'retention'),'pilot':analyze(suites['pilot'],set(),'pilot'),'observations':76,'promotion_authorized':False,'final_data_accessed':False,'general_sota_established':False}
    b,c=result['retention']['metrics']['control'],result['retention']['metrics']['candidate']
    p,q=result['pilot']['metrics']['control'],result['pilot']['metrics']['candidate']
    old=30*b['par2']+8*p['par2'];new=30*c['par2']+8*q['par2']
    result['combined_par2_improvement']=1-new/old if old else 0
    result['meaningful_gain']=c['solved']>b['solved'] or q['solved']>p['solved'] or new<=0.95*old
    result['exact_pairs']=trace['exact_pairs'];result['structural_pairs']=len(trace['structural'])
    result['passed']=result['retention']['passed'] and result['pilot']['passed'] and result['meaningful_gain']
    save(a.output,{**result,'raw':all_docs,'trace':trace});print(json.dumps(result,indent=2),flush=True)
    require(result['passed'],'native no-regression gate failed; do not promote')

def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    q=sub.add_parser('prepare');q.add_argument('--shard',type=int,choices=range(6),required=True);q.add_argument('--manifest',type=Path,required=True)
    for command in ('run','trace'):
        r=sub.add_parser(command);r.add_argument('--commit',required=True)
        for k in ('control','candidate','control-root','drat-trim','lrat-check','output'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
        if command=='run':
            r.add_argument('--suite',choices=['retention','pilot'],required=True);r.add_argument('--shard',type=int,choices=range(6));r.add_argument('--case');r.add_argument('--cache',type=lambda x:Path(x).resolve())
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True);g.add_argument('--commit',required=True)
    a=p.parse_args();{'prepare':prepare,'run':run,'trace':trace,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
