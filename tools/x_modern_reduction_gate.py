#!/usr/bin/env python3
"""Modern CDCL reduction: pinned multi-arm, independently certified development screen."""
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
ARMS={'control':[], 'linear':['--experimental-modern-reduction','linear'],
      'sqrt':['--experimental-modern-reduction','sqrt'],
      'linear3000':['--experimental-modern-reduction','linear3000'],
      'linear-pressure':['--experimental-modern-reduction','linear','--modern-reduction-pressure']}
SCHEDULE={'control':0,'linear':1,'sqrt':2,'linear3000':3,'linear-pressure':1}
MODERN_KEYS={'modern_schedule','modern_next_reduce','modern_demotions','modern_promotions',
             'modern_pressure_reductions','modern_peak_db_bytes','modern_peak_learnt'}
def arm_order(index):
    names=list(ARMS);offset=index%len(names)
    order=names[offset:]+names[:offset]
    return order[::-1] if (index//len(names))%2 else order
def check_policy(rec,arm):
    if rec.get('timed_out') or rec.get('issue') or rec.get('issue_kind'):return
    st=rec.get('stats',{})
    if not st:return
    route=st.get('hybrid_route')
    require(route in (1,2) and st.get('compact_path')==int(route==2),'Hybrid route identity')
    expected=SCHEDULE[arm] if route==1 else 0
    require(st.get('modern_schedule',0)==expected,'modern schedule identity')
    if arm!='control':require(MODERN_KEYS<=st.keys(),'modern telemetry schema')
    if expected==0:require(not any(st.get(k,0) for k in MODERN_KEYS),'inactive policy leakage')
    if arm!='linear-pressure':require(st.get('modern_pressure_reductions',0)==0,'pressure policy leakage')
    if expected:
        require(st['modern_pressure_reductions']<=st['reductions'],'pressure reduction accounting')
        require(st['modern_next_reduce']>0,'missing reduction deadline')
TIME_KEYS={'parse_seconds','solve_seconds','compact_parse_ns','compact_probe_ns','profile_ns'}
def historical():
    return contract(SimpleNamespace(manifest=ROOT/'competition_manifest.json',baseline=ROOT.parent/'evidence/core-v19-baseline.json',x_baseline=ROOT.parent/'evidence/core-x-baseline.json'))
def prepare(a):
    rows,_,_=historical();items=rows[a.shard::6]
    require(not a.manifest.exists(),'overwrite')
    a.manifest.write_text(json.dumps({'count':len(items),'instances':items}))

def paired(a,item,cnf,index,root):
    cnf=cnf.resolve(strict=True);require(cnf.is_file(),'absolute CNF path')
    expected=item['expected'].lower()
    order=arm_order(index);rec={}
    for n in order:
        args=SimpleNamespace(binary=a.control if n=='control' else a.candidate,drat_trim=a.drat_trim,lrat_check=a.lrat_check)
        with tempfile.TemporaryDirectory(dir=root) as w:
            try:
                r=observation(args,'hybrid',{},root,{'expected':expected},cnf,Path(w),extra_native_flags=ARMS[n])
                try:check_policy(r,n)
                except (ValueError,KeyError) as exc:r.update(issue_kind='policy_telemetry_error',issue=str(exc),eligible=False)
            except Exception as exc:r=dict(result='ERROR',issue=type(exc).__name__+': '+str(exc),eligible=False,verified=False)
            rec[n]=r
            print('MODERN_OBSERVATION',item.get('name',item.get('gbd_hash')),n,r['result'],r.get('elapsed'),
                  'proof',r.get('proof_bytes'),'rss',r.get('peak_rss_kib'),'verified',r.get('verified'),'issue',r.get('issue'),flush=True)
    return dict(identity=item,order=order,records=rec)

def pin(a):
    require(benchmark.git_commit(a.control_root)==BASE,'reference source pin')
    require(benchmark.git_commit(Path.cwd())==a.commit,'candidate source pin')
    return dict(baseline_commit=BASE,candidate_commit=a.commit,
                binary_sha256={'control':digest(a.control),'candidate':digest(a.candidate)},
                checkers={'drat':digest(a.drat_trim),'lrat':digest(a.lrat_check)},
                environment=dict(cpu=Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],
                platform=platform.platform(),solver_seconds=SEC,checker_seconds=CHECK,memory_gib_per_process=4,file_cap=CAP,seed=1),flags=FLAGS,arms=ARMS,final_data_accessed=False)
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
                row=paired(a,item,cnf,i*6+a.shard,root);row['resolved_sha256']=digest(cnf)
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
                    require(not any(st.get(k,0) for k in MODERN_KEYS),'inactive reduction policy')
                    if name=='candidate':require(MODERN_KEYS<=st.keys(),'new schema missing')
                    observations.append(dict(stdout=r['stdout'],proof_sha256=digest(proof) if proof.exists() else None,
                                            counters={k:v for k,v in st.items() if k not in TIME_KEYS|MODERN_KEYS}))
                require(observations[0]==observations[1],f'deterministic trace mismatch case {i}, mode {mode}, seed {seed}')
                rows.append(dict(case=i,mode=mode,seed=seed,truth='SAT' if sat else 'UNSAT',proof_sha256=observations[0]['proof_sha256'],
                                 counters=observations[0]['counters']))
    require(len(rows)==296,'trace coverage')
    # Explicit modern policies may change search order. Certify the original
    # input, not equality to a different policy. Hard pigeonholes bypass the
    # Hybrid detector and exercise actual reductions and dynamic LBD reuse.
    modern_rows=[]
    hard=[(*pigeon(8),False),(*pigeon(9),False)]
    fixtures=inputs[:12]+hard
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'input.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(n,cs,sat) in enumerate(fixtures):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            flags=FLAGS if i<12 else ['--no-congruence','--experimental-fast-core','--experimental-literal-cache']
            for name in list(ARMS)[1:]:
                for seed in (1,2):
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    r=benchmark.run_cmd([str(a.candidate),str(cnf),'--proof',str(proof),'--stats-json',str(stats),'--seed',str(seed),*flags,*ARMS[name]],60,4*1024**3)
                    require(not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),f'modern truth/exit {i} {name} {seed}')
                    st=json.loads(stats.read_text())
                    require(st['modern_schedule']==SCHEDULE[name] and MODERN_KEYS<=st.keys(),'modern mode activation')
                    require(st['proof_bytes']==proof.stat().st_size,'modern proof accounting')
                    require(st['modern_next_reduce']>0,'modern deadline')
                    if name!='linear-pressure':require(st['modern_pressure_reductions']==0,'fixed deletion leaked pressure')
                    if sat:ok,_=benchmark.verify_sat(Path(__file__).parent/'check_model.py',cnf,r['stdout'],root)
                    else:ok,_=verify_native_unsat(a.drat_trim,a.lrat_check,cnf,proof,300,st,st.get('hybrid_route')==1)
                    require(ok,'modern independent certificate')
                    modern_rows.append(dict(case=i,arm=name,seed=seed,truth='SAT' if sat else 'UNSAT',
                        proof_sha256=digest(proof),stats=st))
        # Verify explicit policy leaves Compact route unchanged. No large
        # model allocation: an empty clause terminates the packed parser.
        cnf.write_text('p cnf 12582912 1\n0\n')
        for name in list(ARMS)[1:]:
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.candidate),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*FLAGS,*ARMS[name]],30,4*1024**3)
            require(r['exit_code']==20 and not r['timed_out'] and not r['crashed'],'Compact route exit')
            st=json.loads(stats.read_text())
            require(st['hybrid_route']==2 and st['compact_path']==1 and not any(st[k] for k in MODERN_KEYS),'Compact policy isolation')
            ok,_=verify_native_unsat(a.drat_trim,a.lrat_check,cnf,proof,30,st,False)
            require(ok,'Compact route certificate')
    require(len(modern_rows)==112,'modern matrix')
    for name in list(ARMS)[1:]:
        chosen=[r['stats'] for r in modern_rows if r['arm']==name]
        require(any(s['reductions']>0 for s in chosen),'modern reduction not exercised: '+name)
        require(any(s['lbd_improvements']>0 for s in chosen),'dynamic LBD not exercised: '+name)
    save(a.output,{**p,'trace_pairs':len(rows),'rows':rows,'modern_certified':len(modern_rows),'modern_rows':modern_rows,'compact_isolation':4,'passed':True})
    print('PASS exact legacy trace pairs',len(rows),'modern certified observations',len(modern_rows),'Compact isolation 4',flush=True)

def analyze(rows,required,kind):
    errors=[];loss=[];gain=[];rss=[];contradictions=[];metrics={n:dict(solved=0,par2=0.) for n in ('control','candidate')};solved_names=set();ratios=[]
    for p in rows:
        item=p['identity'];key=item.get('name',item.get('gbd_hash'));exp=item['expected'].lower();rs=p['records'];hits={}
        truths={r['result'] for r in rs.values() if r.get('verified')}
        if len(truths)>1:contradictions.append(key)
        for n,r in rs.items():
            ok=valid_record(r,SEC,CAP,CHECK,exp)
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
                median_paired_solved_speedup=statistics.median(ratios) if ratios else None,passed=passed)

def aggregate(a):
    require(benchmark.git_commit(Path.cwd())==a.commit,'harness pin')
    items,required,_=historical();pitems,_=pinned_rows();suites={'retention':[],'pilot':[]};all_docs=[]
    trace=json.loads((a.directory/'exact-trace'/'trace.json').read_text())
    require(trace['baseline_commit']==BASE and trace['candidate_commit']==a.commit and trace['passed'] and trace['trace_pairs']==296 and trace['arms']==ARMS,'trace evidence')
    expected_trace={(i,m,s) for i in range(84) for m in (('hybrid','fast','cache','dynamic','rank') if i<12 or i>=80 else ('hybrid',)) for s in (1,2)}
    require({(x['case'],x['mode'],x['seed']) for x in trace['rows']}==expected_trace and len(trace['rows'])==len(expected_trace),'trace matrix')
    expected_modern={(i,n,s) for i in range(14) for n in list(ARMS)[1:] for s in (1,2)}
    require(trace['modern_certified']==112 and trace['compact_isolation']==4 and len(trace['modern_rows'])==112 and {(x['case'],x['arm'],x['seed']) for x in trace['modern_rows']}==expected_modern,'modern matrix')
    for kind,keys in [('retention',[str(i) for i in range(6)]),('pilot',[x['gbd_hash'] for x in pitems])]:
        for key in keys:
            d=json.loads((a.directory/(kind+'-'+key)/'results.json').read_text());all_docs.append(d)
            require(d['baseline_commit']==BASE and d['candidate_commit']==a.commit and not d['final_data_accessed'] and d['flags']==FLAGS and d['arms']==ARMS,'source/flags pin')
            env=d['environment'];require((env['solver_seconds'],env['checker_seconds'],env['memory_gib_per_process'],env['file_cap'],env['seed'])==(SEC,CHECK,4,CAP,1),'resource pin')
            expected=items[int(key)::6] if kind=='retention' else [next(x for x in pitems if x['gbd_hash']==key)]
            require([p['identity'] for p in d['rows']]==expected,'exact pair coverage')
            for p in d['rows']:
                require(set(p['records'])==set(ARMS),'arm coverage')
                idx=items.index(p['identity']) if kind=='retention' else pitems.index(p['identity'])
                require(p['order']==arm_order(idx),'order pin')
                if kind=='retention':require(p['resolved_sha256']==p['identity']['sha256'],'historical pin')
                else:
                    pinrow=next(r for r in SPEC['rows'] if r['gbd_hash']==key)
                    require(all(p['resolved'][k]==v for k,v in pinrow.items()),'pilot pin')
                for arm,r in p['records'].items():
                    try:check_policy(r,arm)
                    except (ValueError,KeyError) as exc:r.update(issue_kind='policy_telemetry_error',issue=str(exc),eligible=False)
            suites[kind]+=d['rows']
    require(len(suites['retention'])==30 and len(suites['pilot'])==8,'full coverage')
    all_rows=suites['retention']+suites['pilot']
    contradictions=[r['identity'].get('name',r['identity'].get('gbd_hash')) for r in all_rows if len({v['result'] for v in r['records'].values() if v.get('verified')})>1]
    require(not contradictions,'cross-arm verified contradictions')
    comparisons={}
    for arm in list(ARMS)[1:]:
        comparisons[arm]={}
        for kind,rows in suites.items():
            selected=[{**r,'records':{'control':r['records']['control'],'candidate':r['records'][arm]}} for r in rows]
            d=analyze(selected,required if kind=='retention' else set(),kind)
            for row in selected:
                key=row['identity'].get('name',row['identity'].get('gbd_hash'))
                for n,r in row['records'].items():
                    peak=r.get('peak_rss_kib',0)
                    if not 0<peak<=4*1024**2:d['rss_violations'].append([key,n,'invalid or excessive peak RSS'])
            d['passed']=d['passed'] and not d['rss_violations']
            comparisons[arm][kind]=d
        r,p=comparisons[arm]['retention'],comparisons[arm]['pilot']
        b,c=r['metrics']['control'],r['metrics']['candidate'];u,v=p['metrics']['control'],p['metrics']['candidate']
        old=30*b['par2']+8*u['par2'];new=30*c['par2']+8*v['par2']
        improvement=1-new/old if old else 0
        gain=bool(r['new_solves'] or p['new_solves'] or improvement>=.05)
        comparisons[arm].update(combined_par2_improvement=improvement,meaningful_gain=gain,
            passed=r['passed'] and p['passed'] and gain,solved=c['solved']+v['solved'],
            combined_par2=new/38,peak_rss_kib=max((row['records'][arm].get('peak_rss_kib',0) for row in all_rows),default=0),
            pressure_reductions=sum(row['records'][arm].get('stats',{}).get('modern_pressure_reductions',0) for row in all_rows))
    def rank(arm):
        d=comparisons[arm];return (-d['solved'],d['combined_par2'],arm)
    fixed=['linear','sqrt','linear3000']
    qualified_fixed=sorted((n for n in fixed if comparisons[n]['passed']),key=rank)
    qualified=sorted((n for n,d in comparisons.items() if d['passed']),key=rank)
    result=dict(baseline_commit=BASE,candidate_commit=a.commit,trace_pairs=296,modern_certified=112,compact_isolation=4,
        observations=190,comparisons=comparisons,fixed_schedule_ranking=sorted(fixed,key=rank),
        selected_fixed_schedule=qualified_fixed[0] if qualified_fixed else None,
        selected_candidate=qualified[0] if qualified else None,passed=bool(qualified),
        final_data_accessed=False,promotion_authorized=False,general_sota_established=False)
    save(a.output,{**result,'raw':all_docs,'trace':trace});print(json.dumps(result,indent=2),flush=True)
    require(result['passed'],'no modern retention candidate meets the frozen qualification gate')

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
