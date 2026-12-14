#!/usr/bin/env python3
"""Full native qualification: one binary, frozen Hybrid vs integrated Modern Linear."""
import argparse,json,math,platform,re,statistics,tempfile
from pathlib import Path
from types import SimpleNamespace
import benchmark
from x2026_hybrid_m4 import ROOT,SPEC,SEC,CHECK,CAP,MEM,pinned_rows,observation
from x_confirm import contract
from x_resolve import resolve,save,digest,require
from x_m4_policy import valid_record

ARMS={'control':[], 'candidate':['--modern','--modern-reduction','linear']}
REFERENCE='0ab33435c5844a3680e3e403a0fd1b34a90b42e8'
# This exact control solve set was observed in the integrated pilot.
PILOT_REQUIRED={'bf8c8761003704e761ce36db6665f741','80bb5209e88def5643bf5593320b104f','f554b55356a5e0ed39dbf8c1030ebce0'}
RESOURCE={'solver_seconds':60,'checker_seconds':300,'memory_bytes':4*1024**3,'file_cap':2*1024**3,'seed':1}
def historical():
    return contract(SimpleNamespace(manifest=ROOT/'competition_manifest.json',
        baseline=ROOT.parent/'evidence/core-v19-baseline.json',x_baseline=ROOT.parent/'evidence/core-x-baseline.json'))
def source():
    require((SEC,CHECK,MEM,CAP)==(60,300,4*1024**3,2*1024**3),'resource pin')
    return benchmark.git_commit(Path.cwd())
def identities():
    items,required,_=historical();pilot,_=pinned_rows()
    require(len(items)==30 and len(required)==17 and len(pilot)==8,'qualification corpus')
    require(PILOT_REQUIRED<={x['gbd_hash'] for x in pilot},'pilot reference pin')
    return items,required,pilot
def make_pin(a):
    cert=json.loads((a.bundle/'modern-certified.json').read_text())
    require(cert['commit']==source() and cert['passed'] and not cert['final_data_accessed'],'certificate pin')
    require(cert['certified']==410==len(cert['rows']) and all(r['verified'] for r in cert['rows']),'certificate coverage')
    files={n:digest(a.bundle/n) for n in ('satsolv','drat-trim','lrat-check','modern-certified.json')}
    return dict(commit=source(),reference=REFERENCE,arms=ARMS,resource=RESOURCE,files=files,certified=410,final_data_accessed=False)
def pin(a):
    actual=json.loads((a.bundle/'pin.json').read_text())
    require(actual==make_pin(a),'binary/checker/certificate identity')
    return actual
def prepare(a):
    items,_,_=identities();require(not a.manifest.exists(),'overwrite manifest')
    save(a.manifest,{'count':len(items[a.shard::6]),'instances':items[a.shard::6]})
def order(i):
    return ['control','candidate'] if i%2==0 else ['candidate','control']
def pair(a,item,cnf,i,root):
    expected=item['expected'].lower()
    require(expected in ('sat','unsat','unknown'),'unexpected truth metadata')
    records={}
    args=SimpleNamespace(binary=a.bundle/'satsolv',drat_trim=a.bundle/'drat-trim',lrat_check=a.bundle/'lrat-check')
    for arm in order(i):
        with tempfile.TemporaryDirectory(dir=root) as w:
            try:r=observation(args,'hybrid',{},root,{'expected':expected},cnf,Path(w),extra_native_flags=ARMS[arm])
            except Exception as e:r=dict(result='ERROR',issue=type(e).__name__+': '+str(e),verified=False,eligible=False)
            records[arm]=r
            print(item.get('name',item.get('gbd_hash')),arm,r['result'],r.get('elapsed'),'verified',r.get('verified'),'rss',r.get('peak_rss_kib'),'issue',r.get('issue'),flush=True)
    return dict(identity=item,order=order(i),records=records)
def run(a):
    p=pin(a);items,_,pilot=identities()
    doc=dict(pin=p,rows=[],environment={'platform':platform.platform(),'cpu':Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0]})
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        if a.suite=='retention':
            require(a.shard is not None and a.cache is not None,'retention options')
            for i,item in enumerate(items[a.shard::6]):
                cnf=(a.cache/item['path']).resolve(strict=True)
                require(digest(cnf)==item['sha256'],'historical CNF identity')
                row=pair(a,item,cnf,a.shard+i*6,root);row['resolved_sha256']=digest(cnf)
                doc['rows'].append(row);save(a.output,doc)
        else:
            _,urls=pinned_rows();item=next(r for r in pilot if r['gbd_hash']==a.case)
            resolved=resolve(item,urls[a.case],root)
            frozen=next(r for r in SPEC['rows'] if r['gbd_hash']==a.case)
            require(all(resolved[k]==v for k,v in frozen.items()),'frozen pilot input')
            row=pair(a,item,(root/'instance.cnf').resolve(strict=True),pilot.index(item),root)
            row['resolved']=resolved;doc['rows'].append(row);save(a.output,doc)
def analyze(rows,required,kind):
    metrics={n:dict(solved=0,par2=0.) for n in ARMS}
    solved={n:set() for n in ARMS};loss=[];gain=[];errors=[];rss=[];contradictions=[];ratios=[]
    for row in rows:
        item=row['identity'];key=item.get('name',item.get('gbd_hash'));records=row['records'];hits={}
        if len({r['result'] for r in records.values() if r.get('verified')})>1:contradictions.append(key)
        for arm,r in records.items():
            ok=valid_record(r,SEC,CAP,CHECK,item['expected'].lower())
            if not ok:errors.append([key,arm,r.get('issue') or 'invalid record'])
            hit=bool(ok and r.get('eligible'));hits[arm]=hit
            if hit:solved[arm].add(key)
            metrics[arm]['solved']+=hit;metrics[arm]['par2']+=r['elapsed'] if hit else 2*SEC
            peak=r.get('peak_rss_kib',0)
            if not isinstance(peak,(int,float)) or not 0<peak<=MEM//1024:rss.append([key,arm,'absolute'])
            if r.get('sampled_group_rss_kib',0)>MEM//1024:rss.append([key,arm,'process group'])
        if hits['control'] and not hits['candidate']:loss.append(key)
        if hits['candidate'] and not hits['control']:gain.append(key)
        if all(hits.values()):
            b,c=records['control'],records['candidate']
            if c['elapsed']>0:ratios.append(b['elapsed']/c['elapsed'])
            if c['peak_rss_kib']>1.10*b['peak_rss_kib']+65536:rss.append([key,'candidate','paired'])
    for m in metrics.values():m['par2']/=len(rows)
    required_losses=sorted(required-solved['candidate']);reference_losses=sorted(required-solved['control'])
    integrity=not(errors or rss or contradictions or reference_losses)
    passed=integrity and not(loss or required_losses) and metrics['candidate']['par2']<=1.03*metrics['control']['par2']
    return dict(suite=kind,pairs=len(rows),metrics=metrics,paired_losses=loss,new_solves=gain,required_losses=required_losses,
        reference_losses=reference_losses,rss_violations=rss,errors=errors,contradictions=contradictions,
        median_paired_solved_speedup=statistics.median(ratios) if ratios else None,integrity_passed=integrity,passed=passed)
def aggregate(a):
    items,required,pilot=identities()
    # Bundle manifest is downloaded from the same run's successful build/certify job.
    p=json.loads((a.bundle/'pin.json').read_text())
    require(p['commit']==source() and p['reference']==REFERENCE and p['arms']==ARMS and p['resource']==RESOURCE and p['certified']==410 and not p['final_data_accessed'],'qualification pin')
    cert=json.loads((a.bundle/'modern-certified.json').read_text())
    require(digest(a.bundle/'modern-certified.json')==p['files']['modern-certified.json'] and cert['commit']==source() and cert['passed'] and cert['certified']==410==len(cert['rows']) and all(r['verified'] for r in cert['rows']),'certification matrix pin')
    require(set(p['files'])=={'satsolv','drat-trim','lrat-check','modern-certified.json'} and all(re.fullmatch('[0-9a-f]{64}',v) for v in p['files'].values()),'file hashes')
    suites={'retention':[],'pilot':[]};docs=[]
    for kind,keys in [('retention',[str(i) for i in range(6)]),('pilot',[x['gbd_hash'] for x in pilot])]:
        for key in keys:
            d=json.loads((a.directory/(kind+'-'+key)/'result.json').read_text())
            require(d['pin']==p,'same binary, checker and source pin')
            expected=items[int(key)::6] if kind=='retention' else [next(x for x in pilot if x['gbd_hash']==key)]
            require([r['identity'] for r in d['rows']]==expected,'exact pair coverage')
            for i,row in enumerate(d['rows']):
                index=int(key)+i*6 if kind=='retention' else pilot.index(row['identity'])
                require(row['order']==order(index) and set(row['records'])==set(ARMS),'order/arm pin')
                if kind=='retention':require(row['resolved_sha256']==row['identity']['sha256'],'historical hash')
                else:
                    frozen=next(r for r in SPEC['rows'] if r['gbd_hash']==key)
                    require(all(row['resolved'][k]==v for k,v in frozen.items()),'pilot hash')
                for arm,r in row['records'].items():
                    if r.get('command'):
                        flags=['--experimental-x-hybrid','--x-proof-byte-cap',str(CAP),*ARMS[arm]]
                        require(r['command'][-len(flags):]==flags,'executed flags')
                        require(r['command'][0].endswith('/satsolv'),'native executable')
                    if r.get('stats') and arm=='control':
                        st=r['stats']
                        for k in ('tier_promotions','tier_demotions','next_reduction','chrono_backtracks','vmtf_decisions','rephases','inprocess_rounds','preprocess_workspace'):
                            require(st.get(k,0)==0,'control policy leakage: '+k)
            suites[kind]+=d['rows'];docs.append(d)
    require(len(suites['retention'])==30 and len(suites['pilot'])==8,'full coverage')
    r=analyze(suites['retention'],required,'retention');q=analyze(suites['pilot'],PILOT_REQUIRED,'pilot')
    combined={n:dict(solved=r['metrics'][n]['solved']+q['metrics'][n]['solved'],
        par2=(30*r['metrics'][n]['par2']+8*q['metrics'][n]['par2'])/38) for n in ARMS}
    improvement=1-combined['candidate']['par2']/combined['control']['par2'] if combined['control']['par2'] else 0
    gains=len(r['new_solves'])+len(q['new_solves'])
    integrity=r['integrity_passed'] and q['integrity_passed']
    qualified=integrity and r['passed'] and q['passed'] and (gains>0 or improvement>=.05)
    result=dict(commit=source(),reference=REFERENCE,certified=410,observations=76,retention=r,pilot=q,combined=combined,
        combined_par2_improvement=improvement,new_verified_solves=gains,integrity_passed=integrity,qualified=qualified,
        promotion_authorized=False,final_data_accessed=False,general_sota_established=False)
    save(a.output,{**result,'raw':docs,'build_pin':p});print(json.dumps(result,indent=2),flush=True)
    require(integrity,'full qualification execution, certificate or reference integrity failed')
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    q=sub.add_parser('pin');q.add_argument('--bundle',type=lambda x:Path(x).resolve(),required=True)
    q=sub.add_parser('prepare');q.add_argument('--shard',type=int,choices=range(6),required=True);q.add_argument('--manifest',type=Path,required=True)
    q=sub.add_parser('run');q.add_argument('--suite',choices=['retention','pilot'],required=True)
    q.add_argument('--bundle',type=lambda x:Path(x).resolve(),required=True);q.add_argument('--output',type=Path,required=True)
    q.add_argument('--cache',type=lambda x:Path(x).resolve());q.add_argument('--shard',type=int,choices=range(6));q.add_argument('--case')
    q=sub.add_parser('aggregate');q.add_argument('--bundle',type=Path,required=True);q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    q=sub.add_parser('gate');q.add_argument('--summary',type=Path,required=True)
    a=p.parse_args()
    if a.command=='pin':save(a.bundle/'pin.json',make_pin(a))
    elif a.command=='gate':
        d=json.loads(a.summary.read_text())
        require(d['commit']==source() and d['observations']==76 and d['certified']==410 and d['integrity_passed'] and d['qualified'],'full qualification not met; do not promote')
        print('PASS full 38-case native qualification; explicit promotion approval still required')
    else:{'prepare':prepare,'run':run,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
