#!/usr/bin/env python3
"""Resource-limited native memory diagnosis; replay exposed inputs only."""
import argparse,json,os,resource,signal,subprocess,sys,tempfile,time
from pathlib import Path

CASES=['043c91001968a1fbd1ef419540fcb396','80bb5209e88def5643bf5593320b104f','f554b55356a5e0ed39dbf8c1030ebce0']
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
        order=['baseline','compact'] if CASES.index(a.case)%2==0 else ['compact','baseline']
        for name in order:
            with tempfile.TemporaryDirectory(dir=root) as w:
                work=Path(w);proof=work/'proof.out';stats=work/'stats.json';out=work/'stdout.txt'
                flags=SPEC['native_flags']+SPEC['scheduler_extra'] if name=='baseline' else ['--experimental-x-compact']
                cmd=[a.binary,cnf,'--proof',proof,'--stats-json',stats,'--time-limit',str(SEC),'--seed','1',*flags]
                rec=execute(cmd,work,out,work/'stderr.txt',SEC)
                rec.update(result='ERROR',verified=False,eligible=False,stdout_sha256=digest(out))
                if rec['timed_out']:rec['result']='TIMEOUT'
                else:
                    st=statuses(out);rec['status_lines']=st
                    if st==['s UNKNOWN'] and rec['exit_code']==0:rec['result']='UNKNOWN'
                    elif st in (['s SATISFIABLE'],['s UNSATISFIABLE']) and rec['exit_code']==(10 if st[0]=='s SATISFIABLE' else 20):
                        rec['result']='SAT' if rec['exit_code']==10 else 'UNSAT'
                        if item['expected'] in ('sat','unsat'):require(rec['result'].lower()==item['expected'],'known truth disagreement')
                        require(stats.is_file(),'missing stats');s=json.loads(stats.read_text());rec['stats']=s
                        require(s['compact_path']==(name=='compact'),'lane identity')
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
    b,c=(doc['observations'][n] for n in ('baseline','compact'))
    gates={'compact_no_error':c['result']!='ERROR','all_definitive_verified':all(r['verified'] for r in (b,c) if r['result'] in ('SAT','UNSAT')),'no_paired_loss':not b['eligible'] or c['eligible'],'no_truth_conflict':not(b['verified'] and c['verified']) or b['result']==c['result']}
    if a.case==CASES[2]:gates.update(ecc_verified_sat=c['eligible'] and c['result']=='SAT',ecc_rss_below_2_5_gib=c['peak_rss_kib']<=2.5*1024**2)
    if a.case==CASES[1]:gates.update(argumentation_retained=c['eligible'] and c['result']=='SAT')
    doc['gates']=gates;doc['passed']=all(gates.values());doc['promotion_authorized']=False;save(a.output,doc)
    print(json.dumps(gates,indent=2));require(doc['passed'],'compact memory pilot failed; retain evidence')
if __name__=='__main__':main()
