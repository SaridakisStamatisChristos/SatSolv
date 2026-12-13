#!/usr/bin/env python3
"""Resource-limited native memory diagnosis; replay exposed inputs only."""
import argparse,json,os,resource,signal,subprocess,sys,tempfile,time
from pathlib import Path

CASES=['043c91001968a1fbd1ef419540fcb396','80bb5209e88def5643bf5593320b104f','f554b55356a5e0ed39dbf8c1030ebce0','bf8c8761003704e761ce36db6665f741']
MEM=4*1024**3;SEC=60;CHECK=300;CAP=2*1024**3
QUAL='f4025f2b4dc0641f9841fa95474dfd77c3d85a62'

def execute(cmd,cwd,out,err,seconds):
    def limit():
        resource.setrlimit(resource.RLIMIT_AS,(MEM,MEM))
        resource.setrlimit(resource.RLIMIT_FSIZE,(CAP,CAP))
        resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    start=time.monotonic();timed=False
    with out.open('wb') as o,err.open('wb') as e:
        p=subprocess.Popen(list(map(str,cmd)),cwd=cwd,stdout=o,stderr=e,start_new_session=True,preexec_fn=limit)
        while True:
            pid,rc,usage=os.wait4(p.pid,os.WNOHANG)
            if pid:break
            if time.monotonic()-start>=seconds:
                timed=True
                try:os.killpg(p.pid,signal.SIGKILL)
                except ProcessLookupError:pass
                pid,rc,usage=os.wait4(p.pid,0);break
            time.sleep(.005)
        p.returncode=os.waitstatus_to_exitcode(rc)
    elapsed=time.monotonic()-start
    with err.open('rb') as f:
        f.seek(max(0,err.stat().st_size-16384));tail=f.read().decode(errors='replace')
    return {'command':list(map(str,cmd)),'exit_code':p.returncode,'timed_out':timed,'elapsed':elapsed,'peak_rss_kib':usage.ru_maxrss,'stderr_tail':tail}

def main():
    p=argparse.ArgumentParser()
    for k in ('binary','qualification','drat-trim','lrat-check','veripb','output'):p.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    p.add_argument('--case',choices=CASES,required=True);a=p.parse_args()
    # Use the exact resolved input and checker modules, not a new corpus.
    sys.path.insert(0,str(a.qualification/'tools'))
    from x_resolve import dataset,resolve,digest,require,save
    from x2026_development import SPEC,verify,statuses
    from benchmark import git_commit
    require(git_commit(a.qualification)==QUAL,'qualification pin')
    rows,urls=dataset();item=next(r for r in rows if r['gbd_hash']==a.case)
    require(item['split'] in ('train','validation'),'no final inputs')
    pin=next(r for r in SPEC['rows'] if r['gbd_hash']==a.case)
    doc={'identity':item,'commit':git_commit(Path.cwd()),'binary_sha256':digest(a.binary),'memory_bytes':MEM,'solver_seconds':SEC,'checker_seconds':CHECK,'observations':{},'final_data_accessed':False}
    save(a.output,doc)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);resolved=resolve(item,urls[a.case],root)
        require(all(resolved[k]==v for k,v in pin.items()),'frozen CNF mismatch')
        doc['resolved']=resolved;cnf=root/'instance.cnf'
        order=['baseline','compact','hybrid'];offset=CASES.index(a.case)%3;order=order[offset:]+order[:offset]
        for name in order:
            with tempfile.TemporaryDirectory(dir=root) as w:
                work=Path(w);proof=work/'proof.out';stats=work/'stats.json';out=work/'stdout.txt'
                flags=(SPEC['native_flags']+SPEC['scheduler_extra'] if name=='baseline' else ['--experimental-x-'+name])+['--x-proof-byte-cap',str(CAP)]
                cmd=[a.binary,cnf,'--proof',proof,'--stats-json',stats,'--time-limit',str(SEC),'--seed','1',*flags]
                rec=execute(cmd,work,out,work/'stderr.txt',SEC)
                rec.update(result='ERROR',verified=False,eligible=False,stdout_sha256=digest(out),proof_bytes=proof.stat().st_size if proof.is_file() else 0)
                if stats.is_file():
                    rec['stats']=json.loads(stats.read_text())
                    require(rec['stats']['proof_bytes']==rec['proof_bytes']<=CAP,'proof byte ceiling')
                if rec['timed_out']:rec['result']='TIMEOUT'
                else:
                    st=statuses(out);rec['status_lines']=st
                    if st==['s UNKNOWN'] and rec['exit_code']==0:rec['result']='UNKNOWN'
                    elif st in (['s SATISFIABLE'],['s UNSATISFIABLE']) and rec['exit_code']==(10 if st[0]=='s SATISFIABLE' else 20):
                        rec['result']='SAT' if rec['exit_code']==10 else 'UNSAT'
                        if item['expected'] in ('sat','unsat'):require(rec['result'].lower()==item['expected'],'known truth disagreement')
                        require(stats.is_file(),'missing stats');s=json.loads(stats.read_text());rec['stats']=s
                        route=2 if a.case in CASES[1:3] else 1
                        require(s['compact_path']==(name=='compact' or (name=='hybrid' and route==2)),'lane identity')
                        if name=='hybrid':require(s['hybrid_route']==route,'hybrid route')
                        require(s['proof_bytes']==proof.stat().st_size,'proof accounting')
                        if rec['result']=='UNSAT':
                            fmt=s['proof_format'];require(fmt in ('drat','lrat') and (name!='compact' or fmt=='drat'),'proof format')
                            if fmt=='lrat':require(s['parity_refuted']==1 and s['conflicts']==0,'LRAT provenance')
                            rec['proof_sha256']=digest(proof)
                        else:fmt='SAT'
                        ok,detail=verify(a,fmt,cnf,out,proof,s,work);rec['verified']=ok;rec['verification']=detail
                        rec['eligible']=ok and rec['elapsed']<=SEC
                doc['observations'][name]=rec;save(a.output,doc)
                print(a.case,name,rec['result'],'seconds',rec['elapsed'],'peak RSS KiB',rec['peak_rss_kib'],'verified',rec['verified'],'stderr',rec['stderr_tail'][-500:],flush=True)
    b,c,h=(doc['observations'][n] for n in ('baseline','compact','hybrid'))
    truths={r['result'] for r in (b,c,h) if r['verified']}
    gates={'no_compact_or_hybrid_error':all(r['result']!='ERROR' for r in (c,h)),
           'all_definitive_verified':all(r['verified'] for r in (b,c,h) if r['result'] in ('SAT','UNSAT')),
           'no_hybrid_paired_loss':not b['eligible'] or h['eligible'],'no_truth_conflict':len(truths)<=1,
           'proof_ceiling':all(r['proof_bytes']<=CAP for r in (b,c,h))}
    if a.case==CASES[2]:gates.update(ecc_verified_sat=all(r['eligible'] and r['result']=='SAT' for r in (c,h)),ecc_rss_below_2_5_gib=all(r['peak_rss_kib']<=2.5*1024**2 for r in (c,h)))
    if a.case==CASES[1]:gates.update(argumentation_retained=all(r['eligible'] and r['result']=='SAT' for r in (b,c,h)),argumentation_rss_below_2_5_gib=h['peak_rss_kib']<=2.5*1024**2,argumentation_time_nonregression=b['eligible'] and h['eligible'] and h['elapsed']<=1.10*b['elapsed'])
    if a.case==CASES[0]:
        def sustained(r):
            s=r.get('stats',{})
            return not s.get('compact_storage_stop',0) and (r['eligible'] or r['timed_out'] or (r['result']=='UNKNOWN' and (s.get('proof_budget_stop',0) or r['elapsed']>=55)))
        gates.update(graph_compact_sustained=sustained(c),graph_hybrid_sustained=sustained(h))
    if a.case==CASES[3]:gates.update(stable_unsat_retained=h['eligible'] and h['result']=='UNSAT')
    doc['gates']=gates;doc['passed']=all(gates.values());doc['promotion_authorized']=False;save(a.output,doc)
    print(json.dumps(gates,indent=2));require(doc['passed'],'hybrid pilot failed; retain evidence')
if __name__=='__main__':main()
