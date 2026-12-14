#!/usr/bin/env python3
"""Targeted same-build opt-in ablation; no old solver checkouts or holdout runs."""
import argparse,json,os,tempfile,statistics
from pathlib import Path
from types import SimpleNamespace
import benchmark
from x2026_hybrid_m4 import SPEC,SEC,CHECK,CAP,pinned_rows,observation
from x_resolve import resolve,save,digest,require
from x_m4_policy import valid_record
from exhaustive_check import truth
from x_compact_check import pigeon
from proof_formats import verify_native_unsat
FLAG=['--experimental-scaled-eliminate']
BASE='7e3b52b2a718cd412dc575365d62caca6e7ff874'
def pin(a):
    return dict(commit=benchmark.git_commit(Path.cwd()),binary=digest(a.binary),checkers=[digest(a.drat_trim),digest(a.lrat_check)],
        reference=BASE,final_data_accessed=False)
def pair(a,cnf,item,idx,root):
    order=['control','candidate'] if idx%2==0 else ['candidate','control'];records={}
    for arm in order:
        with tempfile.TemporaryDirectory(dir=root) as w:
            r=observation(a,'hybrid',{},root,item,cnf,Path(w),extra_native_flags=FLAG if arm=='candidate' else [])
            if r.get('stats'):
                st=r['stats'];route=st['hybrid_route']
                if arm=='control' or route==2:
                    require(st['scaled_elimination_applied']==st['scaled_elimination_workspace']==0,'policy leakage')
                else:
                    require(st['scaled_elimination_workspace']<=256*1024**2,'workspace estimate limit')
            records[arm]=r
            print(arm,item.get('gbd_hash',item.get('name')),r['result'],r.get('elapsed'),r.get('issue'),flush=True)
    return dict(identity=item,records=records,order=order)
def certify(a):
    rows=[];fixtures=[]
    # Structured formulas with repeated implied supersets and low-degree
    # variables; both SAT and UNSAT, exact truth independent of solver.
    import random
    rng=random.Random(0x5343414c)
    for i in range(32):
        n=8;cs=[]
        for _ in range(10+i%15):
            c=[rng.choice((-1,1))*v for v in rng.sample(range(1,n+1),2)]
            cs.extend([c,c+[rng.choice((-1,1))*v for v in rng.sample([x for x in range(1,n+1) if x not in map(abs,c)],1)]])
        fixtures.append((n,cs,truth(n,cs)))
    fixtures.append((200001,[[1,2],[1,2,3],[-1,4],[-4,2]],True))
    fixtures.append((200001,[[1],[-1,2],[-2,3],[-3]],False))
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'case.cnf';proof=root/'proof';stats=root/'stats.json'
        for i,(n,cs,sat) in enumerate(fixtures):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            for seed in (1,2):
                for mode in ('plain','hybrid'):
                    proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
                    flags=['--no-congruence'] if mode=='plain' else ['--experimental-x-hybrid']
                    r=benchmark.run_cmd([str(a.binary),str(cnf),'--seed',str(seed),'--proof',str(proof),'--stats-json',str(stats),*flags,*FLAG],30,4*1024**3)
                    require(not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if sat else 20),'synthetic truth')
                    st=json.loads(stats.read_text());require(st['proof_bytes']==proof.stat().st_size,'proof accounting')
                    if sat:ok,_=benchmark.verify_sat(Path(__file__).parent/'check_model.py',cnf,r['stdout'],root)
                    else:ok,_=verify_native_unsat(a.drat_trim,a.lrat_check,cnf,proof,30,st,mode=='hybrid')
                    require(ok,'independent certificate')
                    require(st['scaled_elimination_workspace']<=256*1024**2,'workspace estimate')
                    if i==32 and mode=='plain':require(st['scaled_elimination_applied']==1 and st['subsumed_clauses']>0 and st['eliminated_variables']>0,'large variable regime')
                    rows.append(dict(case=i,seed=seed,mode=mode,stats=st,proof=digest(proof)))
    require(len(rows)==136 and any(r['stats']['subsumed_clauses']>0 for r in rows) and any(r['stats']['eliminated_variables']>0 for r in rows),'coverage')
    save(a.output,{**pin(a),'certified':len(rows),'rows':rows,'passed':True})
    print('PASS 136 independently certified synthetic observations',flush=True)
def pilot(a):
    items,urls=pinned_rows();item=next(r for r in items if r['gbd_hash']==a.case)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);resolved=resolve(item,urls[a.case],root)
        p=next(r for r in SPEC['rows'] if r['gbd_hash']==a.case)
        require(all(resolved[k]==v for k,v in p.items()),'frozen pilot pin')
        row=pair(a,root/'instance.cnf',item,items.index(item),root)
        save(a.output,{**pin(a),'row':row,'resolved':resolved})
def aggregate(a):
    items,_=pinned_rows();commit=benchmark.git_commit(Path.cwd())
    cert=json.loads((a.directory/'scaled-synthetic'/'synthetic.json').read_text())
    require(cert['commit']==commit and cert['reference']==BASE and not cert['final_data_accessed'] and cert['passed'] and cert['certified']==136,'synthetic gate')
    rows=[];errors=[];loss=[];gain=[];rss=[];contradictions=[];metrics={n:dict(solved=0,par2=0.) for n in ('control','candidate')};ratios=[]
    for i,item in enumerate(items):
        key=item['gbd_hash'];d=json.loads((a.directory/('scaled-pilot-'+key)/'result.json').read_text());r=d['row']
        require(d['commit']==commit and d['reference']==BASE and not d['final_data_accessed'] and r['identity']==item,'identity pin')
        p=next(x for x in SPEC['rows'] if x['gbd_hash']==key)
        require(all(d['resolved'][k]==v for k,v in p.items()),'resolved input pin')
        require(set(r['records'])=={'control','candidate'} and r['order']==(['control','candidate'] if i%2==0 else ['candidate','control']),'paired coverage')
        rows.append(d);rs=r['records'];hits={}
        if len({v['result'] for v in rs.values() if v.get('verified')})>1:contradictions.append(key)
        for arm,v in rs.items():
            ok=valid_record(v,SEC,CAP,CHECK,item['expected'].lower())
            if not ok:errors.append([key,arm,v.get('issue')])
            hits[arm]=bool(ok and v.get('eligible'));metrics[arm]['solved']+=hits[arm];metrics[arm]['par2']+=v['elapsed'] if hits[arm] else 2*SEC
            if not 0<v.get('peak_rss_kib',0)<=4*1024**2:rss.append([key,arm])
        if hits['control'] and not hits['candidate']:loss.append(key)
        if hits['candidate'] and not hits['control']:gain.append(key)
        if all(hits.values()):
            b,c=rs['control'],rs['candidate'];ratios.append(b['elapsed']/c['elapsed'])
            if c['peak_rss_kib']>1.10*b['peak_rss_kib']+65536:rss.append(key)
    for m in metrics.values():m['par2']/=len(items)
    improvement=1-metrics['candidate']['par2']/metrics['control']['par2']
    promising=not(errors or loss or rss or contradictions) and (bool(gain) or improvement>=.05)
    result=dict(commit=commit,reference=BASE,synthetic_certified=136,observations=16,metrics=metrics,paired_losses=loss,new_solves=gain,
        errors=errors,rss_violations=rss,contradictions=contradictions,par2_improvement=improvement,
        median_paired_solved_speedup=statistics.median(ratios) if ratios else None,promising=promising,
        qualified=False,promotion_authorized=False,final_data_accessed=False)
    save(a.output,{**result,'raw':rows});print(json.dumps(result,indent=2),flush=True)
    require(promising,'targeted screen: no meaningful improvement; do not promote')
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    for command in ('certify','pilot'):
        q=sub.add_parser(command)
        for k in ('binary','drat-trim','lrat-check','output'):q.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
        if command=='pilot':q.add_argument('--case',required=True)
    q=sub.add_parser('aggregate');q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    a=p.parse_args();{'certify':certify,'pilot':pilot,'aggregate':aggregate}[a.command](a)
if __name__=='__main__':main()
