#!/usr/bin/env python3
"""Fresh family-stratified A2/A3 ablation screen. Never a promotion gate."""
import argparse,json,os,platform,tempfile,statistics
from pathlib import Path
from x_resolve import ROOT,dataset,resolve,digest,require,save
from x2026_hybrid_m4 import observation,SPEC,CHECKER,SEC,CHECK,MEM,CAP
from x_m4_policy import valid_record
from benchmark import git_commit

PLAN=ROOT/'omega-a3-training.json'
SOURCE='d7ebfb5d4d57c6c1e72405c8467e3a37303eca02'
ARMS={'control':(),'watches':('--omega-indexed-watches','--omega-compact-watch-cache'),
      'analysis':('--omega-indexed-watches','--omega-compact-watch-cache','--omega-analysis'),
      'closure':('--omega-indexed-watches','--omega-compact-watch-cache','--omega-analysis','--omega-reason-closure')}
SUITES=('deadline','diagnostic')

def plan():
    p=json.loads(PLAN.read_text());rows,urls=dataset()
    excluded={x['gbd_hash'] for x in SPEC['rows']+json.loads((ROOT/'omega-a1-training.json').read_text())['rows']}
    families={}
    for x in sorted(rows,key=lambda x:x['gbd_hash']):
        if x['split']=='train' and x['gbd_hash'] not in excluded:
            families.setdefault(x['family'],x)
    require(p['rows']==[families[f] for f in sorted(families)] and len(families)==28,'frozen selection drift')
    require(p['arms']=={k:list(v) for k,v in ARMS.items()} and p['solver_source']==SOURCE,'arm/source drift')
    require(p['seed']==1 and p['deadline_seconds']==SEC==60 and p['diagnostic_internal_seconds']==8 and
            p['diagnostic_outer_seconds']==20 and p['checker_seconds']==CHECK==300 and
            p['as_bytes']==MEM==4*1024**3 and p['file_bytes']==CAP==2*1024**3 and not p['qualification'] and not p['final_data_accessed'],'contract drift')
    return p,urls

def check(rec,arm,suite,item):
    require(valid_record(rec,SEC if suite=='deadline' else 20,CAP,CHECK,item['expected']),f'invalid {arm}/{suite}: {rec.get("issue")}')
    require(all(0<=rec.get(k,-1)<=MEM//1024 for k in ('peak_rss_kib','sampled_group_rss_kib','sampled_largest_member_rss_kib')),'RSS bound')
    require(set(x for x in rec['command'] if x.startswith('--omega-'))==set(ARMS[arm]),'arm command mismatch')
    st=rec.get('stats',{})
    if st:
        route=st['hybrid_route']
        require(route in (1,2) and st['compact_path']==int(route==2),'route identity')
        require(st['omega_indexed_watches']==int(arm!='control' and route==1),'indexed identity')
        require(st['compact_watch_cache']==int(arm!='control' and route==2),'compact cache identity')
        require(st['omega_analysis']==int(arm in ('analysis','closure')) and st['omega_reason_closure']==int(arm=='closure'),'A3 arm identity')
        require(st['omega_reason_work']<=4096*st['conflicts'],'reason closure work bound')
        require(not any(st['profile_ns'].values()),'profiling unexpectedly active')
        if arm!='closure':require(not any(st[k] for k in ('omega_reason_work','omega_reason_removed','omega_reason_workspace_bytes')),'closure leakage')
    return True

def order(slot,suite):
    a=tuple(ARMS)
    # Balanced Latin-square rotations; reverse each second group and
    # diagnostic order. No runtime-dependent selection or reordering.
    k=slot%4;out=a[k:]+a[:k]
    return tuple(reversed(out)) if (slot//4+(suite=='diagnostic'))%2 else out

def cpu_identity():
    lines=Path('/proc/cpuinfo').read_text().split('\n\n')
    cpu=min(os.sched_getaffinity(0))
    for section in lines:
        d=dict((a.strip(),b.strip()) for row in section.splitlines() if ':' in row for a,b in [row.split(':',1)])
        if d.get('processor')==str(cpu):return {k:d.get(k) for k in ('vendor_id','model name','cpu family','model','stepping','microcode')}
    return {}

def run(a):
    p,urls=plan();item=p['rows'][a.slot]
    require(len(os.sched_getaffinity(0))==1,'one logical CPU required')
    a.binary=a.binary.resolve();a.drat_trim=a.drat_trim.resolve();a.lrat_check=a.lrat_check.resolve()
    d={'experiment':p['experiment'],'slot':a.slot,'identity':item,'solver_source':SOURCE,
       'harness_commit':git_commit(Path.cwd()),'plan_sha256':digest(PLAN),
       'binary_sha256':digest(a.binary),'checker_sha256':{k:digest(v) for k,v in [('drat',a.drat_trim),('lrat',a.lrat_check),('model',CHECKER)]},
       'cpu_affinity':sorted(os.sched_getaffinity(0)),'cpu':cpu_identity(),'platform':platform.platform(),
       'limits':{'deadline_seconds':SEC,'diagnostic_internal':8,'diagnostic_outer':20,'checker_seconds':CHECK,'as_bytes':MEM,'file_bytes':CAP},
       'records':{},'errors':[],'final_data_accessed':False,'promotion_authorized':False}
    save(a.output,d)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        try:
            d['resolved']=resolve(item,urls[item['gbd_hash']],root);save(a.output,d)
        except Exception as e:
            d['errors'].append(type(e).__name__+': '+str(e));save(a.output,d);raise
        cnf=root/'instance.cnf';pin=d['resolved']['cnf_sha256']
        for suite in SUITES:
            d['records'][suite]={}
            for arm in order(a.slot,suite):
                require(digest(cnf)==pin,'CNF changed')
                rec={}
                with tempfile.TemporaryDirectory(dir=root) as w:
                    try:
                        rec=observation(a,'hybrid',{},root,item,cnf,Path(w),diagnostic=suite=='diagnostic',extra_native_flags=ARMS[arm])
                        check(rec,arm,suite,item)
                    except Exception as e:
                        rec['screen_error']=type(e).__name__+': '+str(e);d['errors'].append(f'{suite}/{arm}: '+rec['screen_error'])
                    st=rec.get('stats',{});cpu=rec.get('cpu_seconds',0)
                    if cpu>0 and st:
                        rec['work_per_cpu_second']={k:st[k]/cpu for k in ('propagations','conflicts','decisions') if k in st}
                    d['records'][suite][arm]=rec;save(a.output,d)
                    print('A3_OBS',item['family'],suite,arm,rec.get('result'),rec.get('elapsed'),rec.get('cpu_seconds'),rec.get('screen_error'),flush=True)
        require(digest(cnf)==pin,'CNF changed')
    truths={r['result'] for arms in d['records'].values() for r in arms.values() if r.get('verified')}
    if len(truths)>1:d['errors'].append('verified contradiction');save(a.output,d)
    require(not d['errors'],'screen errors; raw evidence retained')

def aggregate(a):
    p,_=plan();rows=[];errors=[];n=len(p['rows']);valid=[]
    for i,item in enumerate(p['rows']):
        path=a.input/f'omega-a3-screen-{i}'/'result.json'
        if not path.is_file():errors.append(f'missing slot {i}');continue
        d=json.loads(path.read_text());rows.append(d)
        try:
            require(d['identity']==item and d['slot']==i and d['solver_source']==SOURCE and d['plan_sha256']==digest(PLAN),'identity/provenance')
            require(d.get('resolved',{}).get('cnf_sha256') and not d['final_data_accessed'] and not d['promotion_authorized'] and not d['errors'],'scope/errors')
            require(set(d['records'])==set(SUITES),'suite coverage')
            for suite in SUITES:
                require(set(d['records'][suite])==set(ARMS),'arm coverage')
                for arm in ARMS:check(d['records'][suite][arm],arm,suite,item)
            require(len({r['result'] for arms in d['records'].values() for r in arms.values() if r.get('verified')})<=1,'contradiction')
            valid.append(d)
        except Exception as e:errors.append(f'{i}: {e}')
    for key in ('binary_sha256','checker_sha256','harness_commit'):
        if len({json.dumps(x.get(key),sort_keys=True) for x in rows})!=1:errors.append('mixed '+key)
    integrity=not errors and len(valid)==n
    metrics={}
    for arm in ARMS:
        recs=[d['records']['deadline'][arm] for d in valid]
        metrics[arm]={'solved':sum(x['eligible'] for x in recs),'observations':len(recs),
            'par2':sum(x['elapsed'] if x['eligible'] else 2*SEC for x in recs)/n if integrity else None,
            'closure_removed_diagnostic':sum(d['records']['diagnostic'][arm].get('stats',{}).get('omega_reason_removed',0) for d in valid),
            'closure_memo_hits_diagnostic':sum(d['records']['diagnostic'][arm].get('stats',{}).get('omega_reason_hits',0) for d in valid)}
    comparisons=[]
    for prev,arm in [('control','watches'),('watches','analysis'),('analysis','closure'),('control','analysis'),('control','closure')]:
        losses=[];gains=[];ratios={k:[] for k in ('propagations','conflicts','decisions')}
        for d in valid:
            x,y=(d['records']['deadline'][k] for k in (prev,arm))
            if x['eligible'] and not y['eligible']:losses.append(d['identity']['family'])
            if y['eligible'] and not x['eligible']:gains.append(d['identity']['family'])
            x,y=(d['records']['diagnostic'][k] for k in (prev,arm))
            for k in ratios:
                u=x.get('work_per_cpu_second',{}).get(k,0);v=y.get('work_per_cpu_second',{}).get(k,0)
                if u>0 and v>0:ratios[k].append(v/u)
        base=metrics[prev]['par2'];cand=metrics[arm]['par2']
        improvement=(base-cand)/base if base and cand is not None else None
        comparisons.append({'baseline':prev,'candidate':arm,'paired_losses':losses,'new_solves':gains,
            'par2_improvement':improvement,
            'training_screen_passed':integrity and not losses and improvement is not None and improvement>=-.03 and (bool(gains) or improvement>=.05),
            'diagnostic_median_throughput_ratio':{k:statistics.median(v) if v else None for k,v in ratios.items()},
            'diagnostic_ratio_counts':{k:len(v) for k,v in ratios.items()}})
    d={'experiment':p['experiment'],'integrity_passed':integrity,'errors':errors,'expected_rows':n,'valid_rows':len(valid),
       'metrics':metrics,'comparisons':comparisons,'rows':rows,
       'interpretation':'Family-balanced training-only ablation. CPU-rate diagnostics may be censored, are not equal-work speedups. No protected qualification or promotion.',
       'promotion_authorized':False,'final_data_accessed':False}
    save(a.output,d);print(json.dumps({k:v for k,v in d.items() if k!='rows'},indent=2),flush=True)
    require(integrity,'screen integrity failure; no promotion')

def main():
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='command',required=True)
    r=sub.add_parser('run');r.add_argument('--slot',type=int,choices=range(28),required=True)
    for k in ('binary','drat-trim','lrat-check','output'):r.add_argument('--'+k,type=Path,required=True)
    g=sub.add_parser('aggregate')
    for k in ('input','output'):g.add_argument('--'+k,type=Path,required=True)
    a=parser.parse_args();{'run':run,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
