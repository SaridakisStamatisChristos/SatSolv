#!/usr/bin/env python3
"""A2 training screen: same binary, original inputs, certified native outcomes."""
import argparse,json,os,platform,statistics,tempfile
from pathlib import Path
from x_resolve import resolve,digest,require,save
from omega_a1_training import plan,PLAN
from x2026_hybrid_m4 import observation,CHECKER,SEC,CHECK,MEM,CAP
from x_m4_policy import valid_record
from benchmark import git_commit

SOURCE='e38c529613740763814cd0fe5e32fb9bbbf15dc0'
FLAG='--omega-indexed-watches'
ARMS=('control','indexed')
SUITES=('deadline','diagnostic')

def load_prior(path):
    p,urls=plan()
    d=json.loads(path.read_text())
    require(d['experiment']=='OMEGA-A1-002' and d['status']=='PASS' and not d['final_data_accessed'],'prior A1 integrity')
    rows={r['slot']:r for r in d['rows']}
    require(set(rows)==set(range(6)) and all(rows[i]['identity']==x for i,x in enumerate(p['rows'])),'prior identities')
    return p,urls,rows

def check(rec,arm,suite,item):
    limit=SEC if suite=='deadline' else 20
    require(valid_record(rec,limit,CAP,CHECK,item['expected']),f'invalid {arm} {suite}: {rec.get("issue")}')
    require(rec.get('peak_rss_kib',MEM//1024+1)<=MEM//1024,'RSS bound')
    require((FLAG in rec['command'])==(arm=='indexed'),'arm command identity')
    st=rec.get('stats',{})
    if st:
        require(st['hybrid_route']==1 and st['compact_path']==0,'general-lane identity')
        require(st['omega_indexed_watches']==int(arm=='indexed'),'indexed telemetry identity')
        require(not any(st['profile_ns'].values()),'profiling unexpectedly active')
    return True

def run(a):
    p,urls,prior=load_prior(a.prior)
    item=p['rows'][a.slot]
    require(len(os.sched_getaffinity(0))==1,'one logical CPU required')
    a.binary=a.binary.resolve();a.drat_trim=a.drat_trim.resolve();a.lrat_check=a.lrat_check.resolve()
    d={'experiment':'OMEGA-A2-003','slot':a.slot,'identity':item,'solver_source':SOURCE,
       'harness_commit':git_commit(Path.cwd()),'plan_sha256':digest(PLAN),'prior_sha256':digest(a.prior),
       'binary_sha256':digest(a.binary),'checker_sha256':{k:digest(v) for k,v in [('drat',a.drat_trim),('lrat',a.lrat_check),('model',CHECKER)]},
       'cpu_affinity':sorted(os.sched_getaffinity(0)),'cpu':platform.processor(),'platform':platform.platform(),
       'limits':{'deadline_seconds':SEC,'diagnostic_internal':8,'diagnostic_outer':20,'checker_seconds':CHECK,'as_bytes':MEM,'file_bytes':CAP},
       'records':{},'errors':[],'final_data_accessed':False,'promotion_authorized':False}
    save(a.output,d)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        try:
            resolved=resolve(item,urls[item['gbd_hash']],root)
            pin=prior[a.slot]['resolved']
            require(all(resolved[k]==pin[k] for k in ('cnf_sha256','cnf_bytes','source_sha256','source_bytes')),'prior CNF/source mismatch')
            d['resolved']=resolved;save(a.output,d)
        except Exception as e:
            d['errors'].append(type(e).__name__+': '+str(e));save(a.output,d);raise
        cnf=root/'instance.cnf'
        for s,suite in enumerate(SUITES):
            order=ARMS if (a.slot+s)%2==0 else tuple(reversed(ARMS))
            d['records'][suite]={}
            for arm in order:
                require(digest(cnf)==pin['cnf_sha256'],'CNF changed')
                with tempfile.TemporaryDirectory(dir=root) as w:
                    try:
                        rec=observation(a,'hybrid',{},root,item,cnf,Path(w),diagnostic=suite=='diagnostic',
                            extra_native_flags=(FLAG,) if arm=='indexed' else ())
                        check(rec,arm,suite,item)
                    except Exception as e:
                        if 'rec' not in locals():rec={}
                        rec['screen_error']=type(e).__name__+': '+str(e)
                        d['errors'].append(f'{suite}/{arm}: '+rec['screen_error'])
                    d['records'][suite][arm]=rec
                    save(a.output,d)
                    print('A2_OBS',item['family'],suite,arm,rec.get('result'),rec.get('elapsed'),rec.get('cpu_seconds'),rec.get('screen_error'),flush=True)
                    del rec
        require(digest(cnf)==pin['cnf_sha256'],'CNF changed')
    truths={r['result'] for arms in d['records'].values() for r in arms.values() if r.get('verified')}
    require(len(truths)<=1,'verified cross-arm contradiction')
    require(not d['errors'],'screen errors; raw evidence retained')

def aggregate(a):
    p,_,prior=load_prior(a.prior)
    rows=[];errors=[];losses=[];gains=[];ratios=[]
    for i,item in enumerate(p['rows']):
        path=a.input/f'omega-a2-screen-{i}'/'result.json'
        if not path.is_file():errors.append(f'missing slot {i}');continue
        d=json.loads(path.read_text());rows.append(d)
        try:
            require(d['identity']==item and d['slot']==i and d['solver_source']==SOURCE,'slot identity')
            require(d['plan_sha256']==digest(PLAN) and d['prior_sha256']==digest(a.prior),'input provenance')
            require(d['resolved']['cnf_sha256']==prior[i]['resolved']['cnf_sha256'],'CNF pin')
            require(not d['final_data_accessed'] and not d['promotion_authorized'] and not d['errors'],'scope/errors')
            require(set(d['records'])==set(SUITES),'suite coverage')
            for suite in SUITES:
                require(set(d['records'][suite])==set(ARMS),'arm coverage')
                for arm in ARMS:check(d['records'][suite][arm],arm,suite,item)
            require(len({r['result'] for arms in d['records'].values() for r in arms.values() if r.get('verified')})<=1,'contradiction')
            x,y=(d['records']['deadline'][arm] for arm in ARMS)
            if x['eligible'] and not y['eligible']:losses.append(item['family'])
            if y['eligible'] and not x['eligible']:gains.append(item['family'])
            x,y=(d['records']['diagnostic'][arm] for arm in ARMS)
            if all(z.get('stats') and z.get('cpu_seconds',0)>0 for z in (x,y)):
                q={}
                for k in ('propagations','conflicts','decisions'):
                    u=x['stats'][k]/x['cpu_seconds'];v=y['stats'][k]/y['cpu_seconds']
                    q[k]=v/u if u>0 else None
                ratios.append({'family':item['family'],'indexed_over_control':q,'same_result':x['result']==y['result']})
        except Exception as e:errors.append(f'{i}: {e}')
    require(len(rows)<=6,'slot count')
    for key in ('binary_sha256','checker_sha256','harness_commit'):
        if len({json.dumps(x.get(key),sort_keys=True) for x in rows})!=1:errors.append('mixed '+key)
    metrics={}
    for arm in ARMS:
        recs=[x.get('records',{}).get('deadline',{}).get(arm,{}) for x in rows]
        metrics[arm]={'solved':sum(x.get('eligible') is True for x in recs),
            'par2':sum(x['elapsed'] if x.get('eligible') else 2*SEC for x in recs)/6 if len(recs)==6 else None}
    base=metrics['control']['par2'];cand=metrics['indexed']['par2']
    improvement=(base-cand)/base if base and cand is not None else None
    d={'experiment':'OMEGA-A2-003','integrity_passed':not errors and len(rows)==6,'errors':errors,
       'deadline_metrics':metrics,'new_solves':gains,'paired_losses':losses,'par2_improvement':improvement,
       'training_screen_passed':not errors and len(rows)==6 and not losses and improvement is not None and improvement>=-.03 and (bool(gains) or improvement>=.05),
       'diagnostic_throughput_ratios':ratios,'median_propagation_throughput_ratio':statistics.median(v) if (v:=[x['indexed_over_control']['propagations'] for x in ratios if x['indexed_over_control']['propagations'] is not None]) else None,
       'rows':rows,'promotion_authorized':False,'final_data_accessed':False}
    save(a.output,d)
    print(json.dumps({k:v for k,v in d.items() if k!='rows'},indent=2),flush=True)
    require(d['integrity_passed'],'training screen integrity failure; no promotion')

def main():
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='command',required=True)
    r=sub.add_parser('run');r.add_argument('--slot',type=int,choices=range(6),required=True)
    for k in ('prior','binary','drat-trim','lrat-check','output'):r.add_argument('--'+k,type=Path,required=True)
    g=sub.add_parser('aggregate')
    for k in ('prior','input','output'):g.add_argument('--'+k,type=Path,required=True)
    a=parser.parse_args();{'run':run,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
