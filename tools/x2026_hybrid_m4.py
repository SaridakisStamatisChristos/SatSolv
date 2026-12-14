#!/usr/bin/env python3
"""M4 exposed nine-arm 2026 Hybrid replay; no final-input access."""
import argparse,json,os,platform,resource,signal,subprocess,sys,tempfile,time
from pathlib import Path
from x_resolve import ROOT,dataset,selection,resolve,digest,require,save
from x2026_comparator_smoke import ADAPTERS,unpack,smoke
from benchmark import git_commit,drat_verified
from proof_formats import lrat_authorized
from x_m4_policy import evaluate

SPEC=json.loads((ROOT/'x2026-hybrid-pilot.json').read_text())
PINS=json.loads((ROOT/'x2026-comparators.json').read_text())
NATIVE=['default','x','scheduler','compact','hybrid']
NAMES=NATIVE+[e['directory'] for e in PINS['entries']]
SEC=SPEC['solver_seconds'];CHECK=SPEC['checker_seconds'];MEM=SPEC['memory_gib_per_process']*1024**3
CAP=SPEC['output_file_cap_bytes']
CHECKER=Path(__file__).resolve().parent/'check_model_stream.py'

def pinned_rows():
    rows,urls=dataset();selected=selection(rows,'pilot',0)
    require([r['gbd_hash'] for r in selected]==[r['gbd_hash'] for r in SPEC['rows']],'pilot identity/order')
    return selected,urls

def sample_group_rss(group):
    # /proc snapshot is a sampled lower bound on peak simultaneous group RSS.
    total=largest=count=0
    for entry in Path('/proc').iterdir():
        if not entry.name.isdigit():continue
        try:
            raw=(entry/'stat').read_text()
            fields=raw[raw.rindex(')')+2:].split()
            if int(fields[2])!=group:continue
            rss=max(0,int(fields[21]))*os.sysconf('SC_PAGE_SIZE')//1024
            total+=rss;largest=max(largest,rss);count+=1
        except (OSError,ValueError,IndexError):continue
    return total,largest,count

def execute(cmd,cwd,seconds,stdout,stderr):
    env={'PATH':os.environ['PATH'],'HOME':str(cwd),'LANG':'C','LC_ALL':'C','TMPDIR':str(cwd)}
    def limit():
        resource.setrlimit(resource.RLIMIT_AS,(MEM,MEM))
        resource.setrlimit(resource.RLIMIT_FSIZE,(CAP,CAP))
        resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    t=time.monotonic();timed=False
    with stdout.open('wb') as out,stderr.open('wb') as err:
        p=subprocess.Popen(list(map(str,cmd)),cwd=cwd,env=env,stdout=out,stderr=err,start_new_session=True,preexec_fn=limit)
        group_peak=member_peak=samples=member_count=0;next_sample=t
        try:
            while True:
                now=time.monotonic()
                if now>=next_sample:
                    total,largest,count=sample_group_rss(p.pid)
                    group_peak=max(group_peak,total);member_peak=max(member_peak,largest)
                    member_count=max(member_count,count);samples+=1;next_sample=now+.10
                pid,rc,usage=os.wait4(p.pid,os.WNOHANG)
                if pid:break
                if time.monotonic()-t>=seconds:
                    timed=True
                    try:os.killpg(p.pid,signal.SIGKILL)
                    except ProcessLookupError:pass
                    pid,rc,usage=os.wait4(p.pid,0);break
                time.sleep(.005)
            p.returncode=os.waitstatus_to_exitcode(rc)
        finally:
            # Remove descendants after exit, including on timeout.
            try:os.killpg(p.pid,signal.SIGKILL)
            except ProcessLookupError:pass
    elapsed=time.monotonic()-t
    def tail(path):
        with path.open('rb') as f:
            f.seek(max(0,path.stat().st_size-16384));return f.read().decode(errors='replace')
    return {'command':list(map(str,cmd)),'exit_code':p.returncode,'timed_out':timed,'elapsed':elapsed,'cpu_user_seconds':usage.ru_utime,'cpu_system_seconds':usage.ru_stime,'cpu_seconds':usage.ru_utime+usage.ru_stime,'peak_rss_kib':usage.ru_maxrss,'rss_scope':'wait4 rusage plus sampled process-group lower bounds','sampled_group_rss_kib':group_peak,'sampled_largest_member_rss_kib':member_peak,'rss_samples':samples,'max_sampled_members':member_count,'stdout_sha256':digest(stdout),'stderr_sha256':digest(stderr),'stdout_bytes':stdout.stat().st_size,'stderr_bytes':stderr.stat().st_size,'stderr_tail':tail(stderr)}

def statuses(path):
    with path.open('rb') as f:return [line.strip().decode('ascii','replace') for line in f if line.startswith(b's ')]
def verdict_line(path,expected):
    with path.open('rb') as f:return any(line.strip()==expected for line in f)

def verify(a,kind,cnf,log,proof,stats,work):
    if kind=='SAT':
        cmd=[sys.executable,CHECKER,cnf,log];verdict=b'PASS: model satisfies every original clause'
    else:
        if not proof.is_file() or proof.is_symlink() or proof.stat().st_size==0:return False,{'error':'missing/empty/linked proof'}
        if kind=='lrat':
            cmd=[a.lrat_check,cnf,proof];verdict=b'c VERIFIED'
        elif kind=='veripb':
            cmd=[a.veripb,cnf,proof];verdict=b's VERIFIED UNSATISFIABLE'
        else:
            cmd=[a.drat_trim,cnf,proof];verdict=b's VERIFIED'
    out=work/'checker.stdout';err=work/'checker.stderr'
    rec=execute(cmd,work,CHECK,out,err)
    # Strict exact status, including the pinned DRAT trivial-UNSAT exception.
    if kind in ('drat','dpr','grat'):
        with out.open('rb') as f:
            relevant=[line.strip().decode('ascii','replace') for line in f if line.strip().startswith(b's ') or line.strip()==b'c trivial UNSAT']
        ok=not rec['timed_out'] and drat_verified('\n'.join(relevant),rec['exit_code'])
    else:
        with out.open('rb') as f:
            relevant=[line.strip() for line in f if line.strip().startswith(b's ') or line.strip()==verdict]
        ok=not rec['timed_out'] and rec['exit_code']==0 and relevant==[verdict]

    rec.update(verified=ok,checker_sha256=digest(Path(cmd[0])),stdout_tail=out.open('rb').read(4096).decode(errors='replace'),stderr_tail=err.open('rb').read(4096).decode(errors='replace'))
    return ok,rec

def prepare_official(a,root,out):
    archives={}
    for arc in PINS['archives']:
        try:archives[arc['author']]=unpack(arc,PINS['official_commit'],root)
        except Exception as e:archives[arc['author']]={'error':type(e).__name__+': '+str(e)}
    records=[];entries={}
    for e in PINS['entries']:
        try:
            require('source_sha256' in archives[e['author']],'official archive unavailable')
            r=smoke(e,root,out,a.drat_trim,a.veripb,Path(__file__).resolve().parent/'check_model.py')
        except Exception as exc:r={'entry':e,'status':'ERROR','error':type(exc).__name__+': '+str(exc)}
        records.append(r);save(out/'build-summary.json',{'archives':archives,'entries':records})
        if r['status']=='SMOKE_VERIFIED':entries[e['directory']]=e
    return entries

def observation(a,name,entries,root,item,cnf,work,*,profile=False,diagnostic=False,extra_native_flags=()):
    # Diagnostics deliberately reserve finalization time; competitive limits unchanged.
    require(not (profile or diagnostic) or name=='hybrid','profiling only supported for Hybrid diagnostics')
    require(not extra_native_flags or name=='hybrid','extra native flags require Hybrid')
    solver_seconds=8 if profile or diagnostic else SEC
    outer_seconds=20 if profile or diagnostic else SEC
    native=name in NATIVE;proof=work/'proof.out';statsfile=work/'stats.json';log=work/'stdout.txt'
    require(not proof.exists(),'stale proof')
    if native:
        flags=(SPEC['native_flags']+(SPEC['scheduler_extra'] if name=='scheduler' else []) if name in ('x','scheduler') else
               ['--experimental-x-'+name] if name in ('compact','hybrid') else ['--legacy'])
        flags=flags+['--x-proof-byte-cap',str(CAP)]+(['--profile-core'] if profile else [])+list(extra_native_flags)
        cmd=[a.binary,cnf,'--proof',proof,'--stats-json',statsfile,'--time-limit',str(solver_seconds),'--seed','1',*flags];cwd=work;decl='drat'
    else:
        if name not in entries:return {'name':name,'result':'ERROR','verified':False,'eligible':False,'issue_kind':'comparator_preflight_failed','issue':'official build/smoke not qualified'}
        e=entries[name];src=root/e['author']/name/'src';decl,script,adapter=ADAPTERS[(e['author'],name)]
        require(digest(src/'run.sh')==script,'wrapper changed')
        if adapter=='filename':cmd=['bash',src/'run.sh',cnf,proof];cwd=src
        else:
            for exe in ('satsuma','kissat'):(work/exe).symlink_to((src/exe).resolve())
            cmd=['bash',src/'run.sh',cnf];cwd=work
    rec=execute(cmd,cwd,outer_seconds,log,work/'stderr.txt')
    rec.update(name=name,verified=False,eligible=False,result='ERROR',issue=None,issue_kind=None,
               proof_bytes=proof.stat().st_size if proof.is_file() and not proof.is_symlink() else 0)
    def fail(kind,detail):
        rec.update(issue_kind=kind,issue=detail);return rec
    st=statuses(log);rec['status_lines']=st
    definitive=any(x in ('s SATISFIABLE','s UNSATISFIABLE') for x in st)
    stats={};telemetry_error=None
    if native:
        rec['telemetry_state']='missing'
        if statsfile.is_file() and not statsfile.is_symlink():
            try:
                rec['telemetry_bytes']=statsfile.stat().st_size
                # The native schema is a small JSON object. Bound diagnostic reads.
                if rec['telemetry_bytes']>1024*1024:raise ValueError('oversized native telemetry')
                rec['telemetry_sha256']=digest(statsfile)
                stats=json.loads(statsfile.read_text())
                if not isinstance(stats,dict) or not stats:raise ValueError('invalid native telemetry object')
                rec['stats']=stats;rec['telemetry_state']='complete'
            except (ValueError,OSError) as exc:
                stats={};telemetry_error=str(exc);rec['telemetry_state']='invalid'
                rec['telemetry_diagnostic']=telemetry_error
    if rec['proof_bytes']>CAP:return fail('resource_violation','proof byte ceiling exceeded')
    # A kill at the external deadline may interrupt open/write/close of stats.
    # It cannot establish SAT/UNSAT. Preserve incomplete telemetry metadata,
    # charge full PAR2 and require the actual deadline kill, not any crash.
    if rec['timed_out'] and not definitive:
        if native and (rec['exit_code']!=-signal.SIGKILL or st not in ([],['s UNKNOWN'])):
            return fail('invalid_timeout_exit','unexpected exit/status at deadline')
        if native and rec.get('telemetry_bytes',0)>1024*1024:return fail('resource_violation','oversized native telemetry')
        if native and (rec['proof_bytes']==CAP or 'bad_alloc' in rec['stderr_tail'] or 'out of memory' in rec['stderr_tail'].lower()):
            return fail('resource_error','resource failure at deadline')
        rec['result']='TIMEOUT';return rec
    # Successful or definitive completion still requires complete telemetry.
    if telemetry_error is not None:return fail('telemetry_error',telemetry_error)
    if st==['s UNKNOWN'] and rec['exit_code']==0:
        if native and not stats:return fail('telemetry_error','missing native UNKNOWN stats')
        if native and stats.get('proof_bytes')!=rec['proof_bytes']:return fail('telemetry_error','proof accounting mismatch')
        rec['result']='UNKNOWN';return rec
    if st not in (['s SATISFIABLE'],['s UNSATISFIABLE']):
        if definitive:return fail('invalid_definitive_status','contradictory or duplicate status')
        if rec['exit_code']==-signal.SIGXFSZ or rec['proof_bytes']==CAP or 'bad_alloc' in rec['stderr_tail'] or 'out of memory' in rec['stderr_tail'].lower():
            return fail('resource_error','solver resource failure')
        return fail('solver_or_adapter_error','invalid solver status')
    result='SAT' if st==['s SATISFIABLE'] else 'UNSAT';rec['result']=result
    rc=10 if result=='SAT' else 20
    # Even a definitive claim emitted before timeout must be independently checked.
    exit_ok=not rec['timed_out'] and rec['exit_code'] in ((rc,) if native else (0,rc))
    if native:
        if not stats:return fail('telemetry_error','missing native stats for definitive claim')
        if stats.get('proof_bytes')!=rec['proof_bytes']:return fail('telemetry_error','proof accounting mismatch')
        if stats.get('walk_work',0)>250000000 or stats.get('walk_attempts',0)>8:
            return fail('resource_violation','walk budget violation')
        if name=='x' and stats.get('x_decision_triggers',0)!=0:
            return fail('telemetry_error','disabled scheduling leakage')
        if name=='hybrid':
            route=stats.get('hybrid_route')
            if route not in (1,2) or stats.get('compact_path')!=int(route==2):
                return fail('telemetry_error','hybrid route identity')
        elif stats.get('compact_path')!=int(name=='compact'):
            return fail('telemetry_error','native lane identity')
        if result=='SAT' and stats.get('proof_format')!='drat':
            return fail('certificate_format','invalid SAT proof format')
        if result=='UNSAT':
            decl=stats.get('proof_format')
            if decl not in ('drat','lrat') or (decl=='lrat' and (not lrat_authorized(flags,stats) or stats.get('parity_refuted')!=1 or stats.get('conflicts')!=0)):
                return fail('certificate_format','unauthorized native proof format')
            if proof.is_file() and not proof.is_symlink():
                with proof.open('rb') as f:prefix=f.read(1)
                if (decl=='drat' and prefix not in (b'a',b'd')) or (decl=='lrat' and (not prefix or prefix not in b'123456789')):
                    return fail('certificate_format','native proof prefix mismatch')
    rec['declared_proof_format']=decl if result=='UNSAT' else None
    if result=='UNSAT' and proof.is_file() and not proof.is_symlink():
        rec['proof_sha256']=digest(proof)
    ok,detail=verify(a,'SAT' if result=='SAT' else decl,cnf,log,proof,stats,work)
    rec.update(verified=ok,verification=detail,verification_seconds=detail.get('elapsed'),eligible=ok and exit_ok and rec['elapsed']<=outer_seconds)
    if not ok:
        kind=('verification_timeout' if detail.get('timed_out') else
              'certificate_compatibility_unresolved' if result=='UNSAT' and decl in ('dpr','grat') else 'verification_failure')
        return fail(kind,'independent verification failed; definitive result remains ineligible')
    if not exit_ok:return fail('invalid_definitive_exit','verified claim but solver timed out or exited abnormally')
    if item['expected'] in ('sat','unsat') and result.lower()!=item['expected']:
        rec['eligible']=False;return fail('known_truth_disagreement','verified result disagrees with official metadata')
    return rec

def run(a):
    rows,urls=pinned_rows();items=[r for r in rows if r['split']==a.split];require(len(items)==4,'split coverage')
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    specmap={r['gbd_hash']:r for r in SPEC['rows']}
    require(git_commit(a.native_root)==SPEC['native_commit'],'native source pin')
    native_flags=json.loads((a.native_root/'evidence/core-x-baseline.json').read_text())['flags']
    require(native_flags==SPEC['native_flags'],'native flags')
    doc={'exposed_development_only':True,'split':a.split,'harness_commit':git_commit(Path.cwd()),'native_commit':SPEC['native_commit'],'native_binary_sha256':digest(a.binary),'environment':{'platform':platform.platform(),'cpu':Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],'solver_seconds':SEC,'checker_seconds':CHECK,'memory_gib_per_process':4,'file_cap':CAP,'native_seed':1,'official_default_seed':True,'rss_scope':'wait4 plus 100ms process-group samples; not exact peak or aggregate limit','process_tree_memory_limit':False},'checker_sha256':{k:digest(v) for k,v in [('drat',a.drat_trim),('lrat',a.lrat_check),('veripb',a.veripb),('model',CHECKER)]},'rows':[],'certification_passed':False,'final_data_accessed':False}
    save(out/'results.json',doc)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);build=out/'smoke';build.mkdir()
        entries=prepare_official(a,root,build)
        for i,item in enumerate(items):
            pin=specmap[item['gbd_hash']];row={'identity':item,'records':{}}
            doc['rows'].append(row);save(out/'results.json',doc)
            with tempfile.TemporaryDirectory() as case:
                case=Path(case)
                try:
                    resolved=resolve(item,urls[item['gbd_hash']],case)
                    require(all(resolved[k]==v for k,v in pin.items()),'frozen CNF/source mismatch')
                except Exception as e:
                    row['error']=type(e).__name__+': '+str(e);save(out/'results.json',doc);continue
                row['resolved']=resolved;cnf=case/'instance.cnf'
                offset=i+(4 if a.split=='validation' else 0)
                order=NAMES[offset%len(NAMES):]+NAMES[:offset%len(NAMES)]
                if offset%2:order.reverse()
                row['order']=order
                for name in order:
                    with tempfile.TemporaryDirectory(dir=case) as w:
                        work=Path(w)
                        try:rec=observation(a,name,entries,root,item,cnf,work)
                        except Exception as e:rec={'name':name,'result':'ERROR','verified':False,'eligible':False,'issue':type(e).__name__+': '+str(e)}
                        row['records'][name]=rec
                        print(item['gbd_hash'],name,rec['result'],rec.get('elapsed'),'RSS KiB',rec.get('peak_rss_kib'),'proof bytes',rec.get('proof_bytes'),'verification seconds',rec.get('verification_seconds'),rec['verified'],rec.get('issue_kind'),rec.get('issue'),flush=True)
                        save(out/'results.json',doc)
                truths={r['result'] for r in row['records'].values() if r['verified']}
                if len(truths)>1:row['error']='contradictory independently verified results'
    doc['gate']=evaluate(doc['rows'],NAMES,NATIVE,SEC,CAP,CHECK,4)
    doc['certification_passed']=doc['gate']['candidate_passed']
    save(out/'results.json',doc)
    require(doc['certification_passed'],'native candidate or shared input integrity failed; comparator errors reported separately')

def aggregate(a):
    rows,_=pinned_rows();docs=[];allrows=[]
    for split in ('train','validation'):
        d=json.loads((a.directory/split/'results.json').read_text())
        expected=[r for r in rows if r['split']==split]
        require(d['harness_commit']==(a.expected_harness or git_commit(Path.cwd())) and d['native_commit']==SPEC['native_commit'],'source pin')
        env=d['environment'];require(env['solver_seconds']==SEC and env['checker_seconds']==CHECK and env['memory_gib_per_process']==4 and env['file_cap']==CAP,'resource contract')
        require(d['split']==split,'split label')
        require(not d['final_data_accessed'] and [r['identity'] for r in d['rows']]==expected,'split identity')
        for r in d['rows']:
            if 'resolved' in r:
                pin=next(p for p in SPEC['rows'] if p['gbd_hash']==r['identity']['gbd_hash'])
                require(all(r['resolved'][k]==v for k,v in pin.items()),'input pin')
        docs.append(d);allrows.extend(d['rows'])
    gate=evaluate(allrows,NAMES,NATIVE,SEC,CAP,CHECK,8)
    complete=gate['candidate_passed']
    metrics={}
    for split in ('train','validation','all'):
        selected=[r for r in allrows if split=='all' or r['identity']['split']==split]
        metrics[split]={n:{'solved':sum(r['records'].get(n,{}).get('eligible',False) for r in selected),'par2':sum(r['records'][n]['elapsed'] if r['records'].get(n,{}).get('eligible',False) else 2*SEC for r in selected)/len(selected),'errors':sum(bool(r['records'].get(n,{}).get('issue')) or n not in r['records'] for r in selected)} for n in NAMES}
    out={'exposed_development_only':True,'certification_passed':complete,'gate':gate,'source_harness_commit':docs[0]['harness_commit'],'historical_split_gates':[d['certification_passed'] for d in docs],'metrics':metrics,'observations':sum(len(r['records']) for r in allrows),'rows':allrows,'environments':[d['environment'] for d in docs],'final_data_accessed':False,'general_sota_established':False,'promotion_authorized':False}
    save(a.output,out);print(json.dumps({k:v for k,v in out.items() if k!='rows'},indent=2))
    require(complete,'native candidate or shared integrity failed; comparator failures are not candidate defects')

def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    r=sub.add_parser('run');r.add_argument('--split',choices=['train','validation'],required=True)
    for k in ('binary','native-root','drat-trim','lrat-check','veripb','output'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True);g.add_argument('--expected-harness',choices=['5f64fe3160af82f30c1d63bb168b390a94f2b0f7'])
    a=p.parse_args();(run if a.command=='run' else aggregate)(a)
if __name__=='__main__':main()
