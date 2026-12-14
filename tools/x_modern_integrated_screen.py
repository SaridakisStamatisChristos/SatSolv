#!/usr/bin/env python3
"""Same binary, integrated modern configurations, exposed pilot only."""
import argparse,json,tempfile
from pathlib import Path
import benchmark
from x2026_hybrid_m4 import SPEC,SEC,CHECK,CAP,pinned_rows,observation
from x_resolve import resolve,save,digest,require
from x_m4_policy import valid_record
ARMS={'baseline':[], 'modern-linear':['--modern','--modern-reduction','linear'],
      'modern-sqrt':['--modern','--modern-reduction','sqrt'],
      'modern-linear3000':['--modern','--modern-reduction','linear3000']}
def order(i):
    names=list(ARMS);return names[i%len(names):]+names[:i%len(names)]
def run(a):
    rows,urls=pinned_rows();item=next(r for r in rows if r['gbd_hash']==a.case);idx=rows.index(item)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);resolved=resolve(item,urls[a.case],root)
        pin=next(r for r in SPEC['rows'] if r['gbd_hash']==a.case)
        require(all(resolved[k]==v for k,v in pin.items()),'frozen pilot pin')
        records={}
        for arm in order(idx):
            with tempfile.TemporaryDirectory(dir=root) as w:
                try:r=observation(a,'hybrid',{},root,item,root/'instance.cnf',Path(w),extra_native_flags=ARMS[arm])
                except Exception as e:r=dict(result='ERROR',issue=type(e).__name__+': '+str(e),verified=False,eligible=False)
                records[arm]=r
                print(arm,item['gbd_hash'],r['result'],r.get('elapsed'),r.get('issue'),flush=True)
        save(a.output,dict(commit=benchmark.git_commit(Path.cwd()),binary=digest(a.binary),arms=ARMS,
            resource=[SEC,CHECK,CAP,4],identity=item,order=order(idx),resolved=resolved,records=records,final_data_accessed=False))
def aggregate(a):
    items,_=pinned_rows();commit=benchmark.git_commit(Path.cwd());docs=[]
    cert=json.loads((a.directory/'modern-certified'/'modern-certified.json').read_text())
    require(cert['commit']==commit and cert['passed'] and not cert['final_data_accessed'],'integrated certificate source pin')
    require(cert['certified']>=410 and cert['certified']==len(cert['rows']) and all(r['verified'] for r in cert['rows']),'incomplete integrated certificate matrix')
    metrics={k:dict(solved=0,par2=0.,errors=[],losses=[],gains=[],rss_violations=[]) for k in ARMS}
    contradictions=[]
    for i,item in enumerate(items):
        key=item['gbd_hash'];d=json.loads((a.directory/('modern-pilot-'+key)/'result.json').read_text())
        require(d['commit']==commit and d['arms']==ARMS and d['resource']==[SEC,CHECK,CAP,4] and d['identity']==item and d['order']==order(i) and not d['final_data_accessed'],'source/arm/input pin')
        pin=next(r for r in SPEC['rows'] if r['gbd_hash']==key)
        require(all(d['resolved'][k]==v for k,v in pin.items()) and set(d['records'])==set(ARMS),'coverage')
        docs.append(d);rs=d['records'];hits={}
        if len({r['result'] for r in rs.values() if r.get('verified')})>1:contradictions.append(key)
        for arm,r in rs.items():
            m=metrics[arm];ok=valid_record(r,SEC,CAP,CHECK,item['expected'].lower())
            if not ok:m['errors'].append([key,r.get('issue')])
            hits[arm]=bool(ok and r.get('eligible'));m['solved']+=hits[arm];m['par2']+=r['elapsed'] if hits[arm] else 2*SEC
            if not 0<r.get('peak_rss_kib',0)<=4*1024**2:m['rss_violations'].append(key)
        for arm in list(ARMS)[1:]:
            m=metrics[arm]
            if hits['baseline'] and not hits[arm]:m['losses'].append(key)
            if hits[arm] and not hits['baseline']:m['gains'].append(key)
            if hits[arm] and hits['baseline'] and rs[arm]['peak_rss_kib']>1.10*rs['baseline']['peak_rss_kib']+65536:m['rss_violations'].append(key)
    require(len(docs)==8,'pilot coverage')
    for m in metrics.values():m['par2']/=8
    b=metrics['baseline'];integrity=not contradictions and not any(m['errors'] or m['rss_violations'] for m in metrics.values())
    for arm,m in metrics.items():
        m['improvement']=1-m['par2']/b['par2'] if b['par2'] else 0
        m['promising']=arm!='baseline' and integrity and not m['losses'] and m['par2']<=1.03*b['par2'] and (bool(m['gains']) or m['improvement']>=.05)
    ranking=sorted(list(ARMS)[1:],key=lambda k:(-metrics[k]['solved'],metrics[k]['par2'],k))
    selected=next((k for k in ranking if metrics[k]['promising']),None)
    result=dict(commit=commit,observations=32,certified=cert['certified'],metrics=metrics,contradictions=contradictions,integrity_passed=integrity,
        ranking=ranking,selected_for_full_qualification=selected,qualified=False,promotion_authorized=False,final_data_accessed=False)
    save(a.output,{**result,'raw':docs});print(json.dumps(result,indent=2),flush=True)
    require(integrity,'screen execution/certification integrity failure')
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    q=sub.add_parser('run')
    for f in ('binary','drat-trim','lrat-check','output'):q.add_argument('--'+f,type=lambda x:Path(x).resolve(),required=True)
    q.add_argument('--case',required=True)
    q=sub.add_parser('aggregate');q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    q=sub.add_parser('selection');q.add_argument('--summary',type=Path,required=True)
    a=p.parse_args()
    if a.command=='run':run(a)
    elif a.command=='aggregate':aggregate(a)
    else:
        d=json.loads(a.summary.read_text())
        require(d['integrity_passed'] and d['selected_for_full_qualification'],'no integrated profile yet qualifies for full screen')
        print('Selected for qualification, NOT promotion:',d['selected_for_full_qualification'])
if __name__=='__main__':main()
