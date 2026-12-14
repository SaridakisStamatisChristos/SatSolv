#!/usr/bin/env python3
"""A1 training-only attribution; never a qualification or a holdout run."""
import argparse,json,math,os,platform,tempfile
from pathlib import Path
from statistics import median
from x_resolve import ROOT,dataset,resolve,digest,require,save
from x2026_hybrid_m4 import observation, CHECKER, SPEC, SEC, CHECK, MEM, CAP
from benchmark import git_commit

PLAN=ROOT/'omega-a1-training.json'
def plan():
    p=json.loads(PLAN.read_text())
    rows,urls=dataset()
    excluded={x['gbd_hash'] for x in SPEC['rows']}
    families={x['family'] for x in rows if x['split']=='train' and x['gbd_hash'] in excluded}
    selected=[]
    for x in rows:
        if x['split']=='train' and x['family'] not in families and x['gbd_hash'] not in excluded:
            selected.append(x);families.add(x['family'])
            if len(selected)==6:break
    require(selected==p['rows'] and len(selected)==6,'frozen training sample mismatch')
    require(p['repetitions']==2 and p['seed']==1 and p['solver_internal_seconds']==8 and p['solver_outer_seconds']==20 and p['checker_seconds']==CHECK==300 and SEC==60 and MEM==4*1024**3 and CAP==2*1024**3,'contract drift')
    return p,urls

def run(a):
    p,urls=plan()
    item=p['rows'][a.slot]
    a.binary=a.binary.resolve();a.drat_trim=a.drat_trim.resolve();a.lrat_check=a.lrat_check.resolve()
    require(len(os.sched_getaffinity(0))==1,'one logical CPU required')
    d={'experiment':p['experiment'],'slot':a.slot,'identity':item,
       'plan_sha256':digest(PLAN),'source_commit':git_commit(Path.cwd()),
       'binary_sha256':digest(a.binary),'checker_sha256':{k:digest(v) for k,v in [('drat',a.drat_trim),('lrat',a.lrat_check),('model',CHECKER)]},
       'cpu_affinity':sorted(os.sched_getaffinity(0)),'cpu':platform.processor(),'platform':platform.platform(),
       'limits':{'internal_seconds':8,'outer_seconds':20,'check_seconds':CHECK,'as_bytes':MEM,'file_bytes':CAP},
       'final_data_accessed':False,'qualification':False,'records':[]}
    save(a.output,d)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        try:
            d['resolved']=resolve(item,urls[item['gbd_hash']],root)
        except Exception as e:
            d['resolution_error']=type(e).__name__+': '+str(e);save(a.output,d);raise
        cnf=root/'instance.cnf';pin=d['resolved']['cnf_sha256']
        for rep in range(2):
            order=(False,True) if (a.slot+rep)%2==0 else (True,False)
            for profile in order:
                require(digest(cnf)==pin,'CNF changed before observation')
                with tempfile.TemporaryDirectory(dir=root) as w:
                    try:
                        rec=observation(a,'hybrid',{},root,item,cnf,Path(w),profile=profile,diagnostic=True)
                    except Exception as e:
                        rec={'result':'ERROR','issue':type(e).__name__+': '+str(e),'verified':False}
                rec.update(repetition=rep,profile=profile)
                st=rec.get('stats',{});cpu=rec.get('cpu_seconds',0)
                if cpu>0 and st:
                    rec['work_per_cpu_second']={k:st[k]/cpu for k in ('propagations','conflicts','decisions') if k in st}
                if profile and st:
                    phases=st.get('profile_ns',{})
                    total=sum(phases.values())
                    rec['phase_wall_seconds']={k:v/1e9 for k,v in phases.items()}
                    rec['phase_accounting_fraction']=total/1e9/st['solve_seconds'] if st.get('solve_seconds',0)>0 else None
                if not profile and any(st.get('profile_ns',{}).values()):
                    rec['issue']='disabled profile emitted phase timing'
                d['records'].append(rec);save(a.output,d)
                print(item['family'],rep,profile,rec['result'],rec.get('cpu_seconds'),rec.get('issue'),flush=True)
        require(digest(cnf)==pin,'CNF changed during observation')
    require(len(d['records'])==4 and not any(x.get('issue') for x in d['records']),'diagnostic errors; evidence retained')
    require(len({x['result'] for x in d['records'] if x.get('verified')})<=1,'verified contradiction')

def aggregate(a):
    p,_=plan(); rows=[]; errors=[]; ratios=[]
    for slot,item in enumerate(p['rows']):
        file=a.input/f'omega-a1-training-{slot}'/'result.json'
        if not file.is_file():
            errors.append(f'missing slot {slot}');continue
        d=json.loads(file.read_text());rows.append(d)
        if d['identity']!=item or d['plan_sha256']!=digest(PLAN) or d['final_data_accessed'] or d['qualification']:
            errors.append(f'identity/plan violation {slot}')
        records=d['records']
        if len(records)!=4 or {(x['repetition'],x['profile']) for x in records}!={(r,b) for r in range(2) for b in (False,True)} or any(x.get('issue') for x in records):
            errors.append(f'incomplete/error observations {slot}');continue
        if len({x['result'] for x in records if x.get('verified')})>1:
            errors.append(f'verified contradiction {slot}')
        for rep in range(2):
            off,on=(next(x for x in records if x['repetition']==rep and x['profile']==b) for b in (False,True))
            # Deadline-censored search cannot measure equal-work overhead.
            keys=('propagations','conflicts','decisions','restarts','learnt_clauses','proof_bytes')
            if off.get('verified') and on.get('verified') and off['result']==on['result'] and off.get('cpu_seconds',0)>0 and all(k in off.get('stats',{}) and off['stats'][k]==on.get('stats',{}).get(k) for k in keys):
                ratios.append({'slot':slot,'rep':rep,'cpu_ratio_on_off':on['cpu_seconds']/off['cpu_seconds']})
    if len({d.get('source_commit') for d in rows})>1:errors.append('mixed source commits')
    d={'experiment':p['experiment'],'status':'PASS' if not errors else 'INCOMPLETE','errors':errors,
       'rows':rows,'equal_counter_verified_cpu_ratios':ratios,
       'median_cpu_ratio':median(x['cpu_ratio_on_off'] for x in ratios) if ratios else None,
       'interpretation':'Descriptive paired diagnostics, not exact CPU-budget matches or competitive qualification. Per-phase wall time is not CPU time. PMU and allocator counters not collected.',
       'qualification':False,'final_data_accessed':False}
    save(a.output,d);print(json.dumps({k:v for k,v in d.items() if k!='rows'},indent=2));require(not errors,'incomplete training diagnostics')

def main():
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='command',required=True)
    r=sub.add_parser('run');r.add_argument('--slot',type=int,choices=range(6),required=True)
    for name in ('binary','drat-trim','lrat-check','output'):r.add_argument('--'+name,type=Path,required=True)
    g=sub.add_parser('aggregate');g.add_argument('--input',type=Path,required=True);g.add_argument('--output',type=Path,required=True)
    a=parser.parse_args();{'run':run,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
