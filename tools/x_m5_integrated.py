#!/usr/bin/env python3
"""M5.3 integrated native Hybrid pair qualification, historical retention + exposed pilot."""
import argparse,json,math,platform,statistics,tempfile
from pathlib import Path
from types import SimpleNamespace
from x2026_hybrid_m4 import ROOT,SPEC,SEC,CHECK,CAP,pinned_rows,observation
from x_m4_policy import valid_record
from x_confirm import contract
from x_resolve import resolve,save,digest,require
from benchmark import git_commit
from x_m5_full_budget import route

FLAGS={'control':['--experimental-x-hybrid'],'candidate':['--experimental-x-hybrid','--experimental-x-hybrid-combined']}
SEEDS=(1,2,3)
ORIGINAL='7a1a38504009ae552dcac16c573757abb1dceede'
def historical():
    return contract(SimpleNamespace(manifest=ROOT/'competition_manifest.json',baseline=ROOT.parent/'evidence/core-v19-baseline.json',x_baseline=ROOT.parent/'evidence/core-x-baseline.json'))
def pilot():
    rows,urls=pinned_rows();return rows,urls
def prepare(a):
    rows,_,_=historical();items=rows[a.shard::6]
    require(not a.manifest.exists(),'overwrite')
    a.manifest.write_text(json.dumps({'count':len(items),'instances':items}))

def paired(a,item,cnf,seed,index,workroot):
    cnf=cnf.resolve(strict=True)
    require(cnf.is_file(),'CNF must be a regular file before changing subprocess cwd')
    expected=item['expected'].lower()
    require(expected in ('sat','unsat','unknown'),'expected truth metadata')
    order=list(FLAGS)
    if index%2:order.reverse()
    rec={}
    for n in order:
        with tempfile.TemporaryDirectory(dir=workroot) as w:
            try:r=observation(a,'hybrid',{},workroot,{'expected':expected},cnf,Path(w),native_flags=FLAGS[n],internal_seconds=SEC,seed=seed)
            except Exception as exc:r=dict(result='ERROR',issue=type(exc).__name__+': '+str(exc),eligible=False,verified=False)
            st=r.get('stats') or {}
            if st:
                active=int(n=='candidate' and st.get('hybrid_route')==1)
                if st.get('hybrid_combined_active')!=active or st.get('hybrid_route') not in (1,2) or st.get('compact_path')!=int(st.get('hybrid_route')==2):
                    r.update(issue='combined dispatch mismatch',eligible=False)
            r['flags']=FLAGS[n];rec[n]=r
            print(item.get('name',item.get('gbd_hash')),seed,n,r['result'],r.get('elapsed'),'proof',r.get('proof_bytes'),'rss',r.get('peak_rss_kib'),'verified',r.get('verified'),'issue',r.get('issue'),flush=True)
    return dict(identity=item,seed=seed,order=order,records=rec)

def run(a):
    require(git_commit(Path.cwd())==a.commit,'harness pin')
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    require(git_commit(a.native_root)==ORIGINAL,'frozen integrated solver source')
    doc=dict(commit=a.commit,native_commit=ORIGINAL,binary_sha256=digest(a.binary),checkers={'drat':digest(a.drat_trim),'lrat':digest(a.lrat_check)},
             environment=dict(cpu=Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],platform=platform.platform(),solver_seconds=SEC,checker_seconds=CHECK,memory_gib_per_process=4,file_cap=CAP),rows=[],final_data_accessed=False)
    save(out/'results.json',doc)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        if a.suite=='retention':
            items,_,_=historical();items=items[a.shard::6]
            for i,item in enumerate(items):
                cnf=(a.cache/item['path']).resolve(strict=True);require(digest(cnf)==item['sha256'],'historical CNF digest')
                row=paired(a,item,cnf,1,i+a.shard,root);row['resolved_sha256']=digest(cnf)
                doc['rows'].append(row);save(out/'results.json',doc)
        else:
            items,urls=pilot();item=next(r for r in items if r['gbd_hash']==a.case)
            resolved=resolve(item,urls[a.case],root)
            pin=next(r for r in SPEC['rows'] if r['gbd_hash']==a.case)
            require(all(resolved[k]==v for k,v in pin.items()),'frozen pilot CNF')
            for seed in SEEDS:
                row=paired(a,item,root/'instance.cnf',seed,items.index(item)+seed,root)
                row['resolved']=resolved;row['route']=route(resolved)
                for n,r in row['records'].items():
                    st=r.get('stats') or {}
                    if st and st.get('hybrid_route')!=(2 if row['route']=='compact' else 1):
                        r.update(issue='route estimate mismatch',eligible=False)
                doc['rows'].append(row);save(out/'results.json',doc)

def analyze(rows,required,kind):
    errors=[];loss=[];gain=[];rss=[];contradictions=[];metrics={n:dict(solved=0,par2=0.) for n in FLAGS};solved_names=set();ratios=[]
    for p in rows:
        item=p['identity'];key=item.get('name',item.get('gbd_hash'));keyseed=[key,p['seed']]
        exp=item['expected'].lower();rs=p['records'];hits={}
        truths={r['result'] for r in rs.values() if r.get('verified')}
        if len(truths)>1:contradictions.append(keyseed)
        for n,r in rs.items():
            ok=valid_record(r,SEC,CAP,CHECK,exp)
            if not ok:errors.append([*keyseed,n,r.get('issue') or 'invalid record'])
            hit=bool(ok and r.get('eligible'));hits[n]=hit
            metrics[n]['solved']+=hit;metrics[n]['par2']+=r['elapsed'] if hit else 2*SEC
        if hits['candidate']:solved_names.add(key)
        if hits['control'] and not hits['candidate']:loss.append(keyseed)
        if hits['candidate'] and not hits['control']:gain.append(keyseed)
        if all(hits.values()):
            b,c=rs['control'],rs['candidate'];ratios.append(b['elapsed']/c['elapsed'])
            if c.get('peak_rss_kib',0)>1.10*b.get('peak_rss_kib',0)+65536 or not min(b.get('peak_rss_kib',0),c.get('peak_rss_kib',0)):rss.append(keyseed)
    for m in metrics.values():m['par2']/=len(rows)
    required_losses=sorted(required-solved_names)
    passed=not(errors or loss or rss or contradictions or required_losses) and metrics['candidate']['par2']<=1.05*metrics['control']['par2']
    return dict(suite=kind,pairs=len(rows),metrics=metrics,paired_losses=loss,new_solves=gain,required_losses=required_losses,rss_violations=rss,errors=errors,contradictions=contradictions,
                median_paired_solved_speedup=statistics.median(ratios) if ratios else None,passed=passed)

def aggregate(a):
    require(git_commit(Path.cwd())==a.commit,'harness pin')
    items,required,_=historical();pitems,_=pilot();suites={'retention':[],'pilot':[]};all_docs=[]
    for kind,keys in [('retention',[str(i) for i in range(6)]),('pilot',[x['gbd_hash'] for x in pitems])]:
        for key in keys:
            d=json.loads((a.directory/(kind+'-'+key)/'results.json').read_text());all_docs.append(d)
            expected_commit=ORIGINAL if kind=='pilot' else a.commit
            require(d['commit']==expected_commit and not d['final_data_accessed'],'source pin')
            if kind=='retention':require(d['native_commit']==ORIGINAL,'frozen source pin')
            env=d['environment'];require((env['solver_seconds'],env['checker_seconds'],env['memory_gib_per_process'],env['file_cap'])==(SEC,CHECK,4,CAP),'resource pin')
            expected=[(x,1) for x in items[int(key)::6]] if kind=='retention' else [(next(x for x in pitems if x['gbd_hash']==key),s) for s in SEEDS]
            require([(p['identity'],p['seed']) for p in d['rows']]==expected,'exact pair coverage')
            for p in d['rows']:
                require(set(p['records'])==set(FLAGS) and all(p['records'][n]['flags']==f for n,f in FLAGS.items()),'arm pin')
                if kind=='retention':require(p['resolved_sha256']==p['identity']['sha256'],'historical pin')
                else:
                    pin=next(r for r in SPEC['rows'] if r['gbd_hash']==key)
                    require(all(p['resolved'][k]==v for k,v in pin.items()) and p['route']==route(p['resolved']),'pilot pin')
            suites[kind]+=d['rows']
    require(len(suites['retention'])==30 and len(suites['pilot'])==24,'full coverage')
    result={'commit':a.commit,'native_commit':ORIGINAL,'reused_pilot_run':49253881892,'retention':analyze(suites['retention'],required,'retention'),'pilot':analyze(suites['pilot'],set(),'pilot'),'observations':108,'promotion_authorized':False,'final_data_accessed':False,'general_sota_established':False}
    result['passed']=result['retention']['passed'] and result['pilot']['passed']
    save(a.output,{**result,'raw':all_docs});print(json.dumps(result,indent=2),flush=True)
    require(result['passed'],'M5.3 retention/pilot gate failed; negative evidence preserved')

def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    q=sub.add_parser('prepare');q.add_argument('--shard',type=int,choices=range(6),required=True);q.add_argument('--manifest',type=Path,required=True)
    r=sub.add_parser('run');r.add_argument('--suite',choices=['retention','pilot'],required=True);r.add_argument('--shard',type=int,choices=range(6));r.add_argument('--case');r.add_argument('--cache',type=lambda x:Path(x).resolve());r.add_argument('--native-root',type=Path,required=True);r.add_argument('--commit',required=True)
    for k in ('binary','drat-trim','lrat-check','output'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True);g.add_argument('--commit',required=True)
    a=p.parse_args();{'prepare':prepare,'run':run,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
