#!/usr/bin/env python3
"""Preregistered six-arm 2026 development pilot; no final-data access."""
import argparse,json,os,platform,resource,signal,subprocess,sys,tempfile,time
from pathlib import Path
from x_resolve import ROOT,dataset,selection,resolve,digest,require,save
from x2026_comparator_smoke import ADAPTERS,unpack,smoke
from benchmark import git_commit

SPEC=json.loads((ROOT/'x2026-development-pilot.json').read_text())
PINS=json.loads((ROOT/'x2026-comparators.json').read_text())
NAMES=['x','scheduler']+[e['directory'] for e in PINS['entries']]
SEC=SPEC['solver_seconds'];CHECK=SPEC['checker_seconds'];MEM=SPEC['memory_gib_per_process']*1024**3
CAP=SPEC['output_file_cap_bytes']
CHECKER=Path(__file__).resolve().parent/'check_model_stream.py'

def pinned_rows():
    rows,urls=dataset();selected=selection(rows,'pilot',0)
    require([r['gbd_hash'] for r in selected]==[r['gbd_hash'] for r in SPEC['rows']],'pilot identity/order')
    return selected,urls

def execute(cmd,cwd,seconds,stdout,stderr):
    env={'PATH':os.environ['PATH'],'HOME':str(cwd),'LANG':'C','LC_ALL':'C','TMPDIR':str(cwd)}
    def limit():
        resource.setrlimit(resource.RLIMIT_AS,(MEM,MEM))
        resource.setrlimit(resource.RLIMIT_FSIZE,(CAP,CAP))
        resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    t=time.monotonic();timed=False
    with stdout.open('wb') as out,stderr.open('wb') as err:
        p=subprocess.Popen(list(map(str,cmd)),cwd=cwd,env=env,stdout=out,stderr=err,start_new_session=True,preexec_fn=limit)
        try:p.wait(timeout=seconds)
        except subprocess.TimeoutExpired:
            timed=True
            try:os.killpg(p.pid,signal.SIGKILL)
            except ProcessLookupError:pass
            p.wait()
        finally:
            # Remove any remaining descendants even after wrapper exit.
            try:os.killpg(p.pid,signal.SIGKILL)
            except ProcessLookupError:pass
    return {'command':list(map(str,cmd)),'exit_code':p.returncode,'timed_out':timed,'elapsed':time.monotonic()-t,'stdout_sha256':digest(stdout),'stderr_sha256':digest(stderr),'stdout_bytes':stdout.stat().st_size,'stderr_bytes':stderr.stat().st_size}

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
    ok=not rec['timed_out'] and rec['exit_code']==0 and verdict_line(out,verdict)
    rec.update(verified=ok,checker_sha256=digest(Path(cmd[0])),stdout_tail=out.open('rb').read(4096).decode(errors='replace'),stderr_tail=err.open('rb').read(4096).decode(errors='replace'))
    return ok,rec

def prepare_official(a,root,out):
    archives={}
    for arc in PINS['archives']:archives[arc['author']]=unpack(arc,PINS['official_commit'],root)
    records=[];entries={}
    for e in PINS['entries']:
        r=smoke(e,root,out,a.drat_trim,a.veripb,Path(__file__).resolve().parent/'check_model.py')
        records.append(r);save(out/'build-summary.json',{'archives':archives,'entries':records})
        require(r['status']=='SMOKE_VERIFIED','official smoke failed '+e['directory'])
        entries[e['directory']]=e
    return entries

def observation(a,name,entries,root,item,cnf,work):
    native=name in ('x','scheduler');proof=work/'proof.out';statsfile=work/'stats.json';log=work/'stdout.txt'
    require(not proof.exists(),'stale proof')
    if native:
        flags=SPEC['native_flags']+(SPEC['scheduler_extra'] if name=='scheduler' else [])
        cmd=[a.binary,cnf,'--proof',proof,'--stats-json',statsfile,'--time-limit',str(SEC),'--seed','1',*flags];cwd=work;decl='drat'
    else:
        e=entries[name];src=root/e['author']/name/'src';decl,script,adapter=ADAPTERS[(e['author'],name)]
        require(digest(src/'run.sh')==script,'wrapper changed')
        if adapter=='filename':cmd=['bash',src/'run.sh',cnf,proof];cwd=src
        else:
            for exe in ('satsuma','kissat'):(work/exe).symlink_to((src/exe).resolve())
            cmd=['bash',src/'run.sh',cnf];cwd=work
    rec=execute(cmd,cwd,SEC,log,work/'stderr.txt')
    rec.update(name=name,verified=False,eligible=False,result='ERROR',issue=None)
    if rec['timed_out']:rec['result']='TIMEOUT';return rec
    st=statuses(log);rec['status_lines']=st
    if st==['s UNKNOWN'] and rec['exit_code']==0:rec['result']='UNKNOWN';return rec
    if st not in (['s SATISFIABLE'],['s UNSATISFIABLE']):rec['issue']='invalid solver status';return rec
    result='SAT' if st==['s SATISFIABLE'] else 'UNSAT';rec['result']=result
    rc=10 if result=='SAT' else 20
    if rec['exit_code'] not in ((rc,) if native else (0,rc)):
        rec['issue']='invalid exit code';return rec
    if item['expected'] in ('sat','unsat') and result.lower()!=item['expected']:
        rec['issue']='official known truth disagreement';return rec
    stats={}
    if native:
        if not statsfile.is_file():rec['issue']='missing native stats';return rec
        stats=json.loads(statsfile.read_text());rec['stats']=stats
        if stats.get('proof_bytes')!=(proof.stat().st_size if proof.is_file() else 0):
            rec['issue']='proof accounting mismatch';return rec
        if stats.get('walk_work',0)>250000000 or stats.get('walk_attempts',0)>8:
            rec['issue']='walk budget violation';return rec
        if name=='x' and stats.get('x_decision_triggers',0)!=0:
            rec['issue']='disabled scheduling leakage';return rec
        if result=='SAT' and stats.get('proof_format')!='drat':
            rec['issue']='invalid SAT proof format';return rec
        if result=='UNSAT':
            decl=stats.get('proof_format')
            if decl not in ('drat','lrat') or (decl=='lrat' and (stats.get('parity_refuted')!=1 or stats.get('conflicts')!=0)):
                rec['issue']='unauthorized native proof format';return rec
    if result=='UNSAT' and proof.is_file() and not proof.is_symlink():
        rec['proof_sha256']=digest(proof);rec['proof_bytes']=proof.stat().st_size
    ok,detail=verify(a,'SAT' if result=='SAT' else decl,cnf,log,proof,stats,work)
    rec.update(verified=ok,verification=detail,eligible=ok and rec['elapsed']<=SEC)
    if not ok:rec['issue']='independent verification failed or unsupported proof'
    return rec

def run(a):
    rows,urls=pinned_rows();items=[r for r in rows if r['split']==a.split];require(len(items)==4,'split coverage')
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    specmap={r['gbd_hash']:r for r in SPEC['rows']}
    require(git_commit(a.native_root)==SPEC['native_commit'],'native source pin')
    native_flags=json.loads((a.native_root/'evidence/core-x-baseline.json').read_text())['flags']
    require(native_flags==SPEC['native_flags'],'native flags')
    doc={'split':a.split,'harness_commit':git_commit(Path.cwd()),'native_commit':SPEC['native_commit'],'native_binary_sha256':digest(a.binary),'environment':{'platform':platform.platform(),'cpu':Path('/proc/cpuinfo').read_text().split('model name',1)[-1].splitlines()[0],'solver_seconds':SEC,'checker_seconds':CHECK,'memory_gib_per_process':4,'file_cap':CAP,'native_seed':1,'official_default_seed':True},'checker_sha256':{k:digest(v) for k,v in [('drat',a.drat_trim),('lrat',a.lrat_check),('veripb',a.veripb),('model',CHECKER)]},'rows':[],'certification_passed':False,'final_data_accessed':False}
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
                offset=i+(3 if a.split=='validation' else 0)
                order=NAMES[offset%6:]+NAMES[:offset%6]
                if (offset//6)%2:order.reverse()
                row['order']=order
                for name in order:
                    with tempfile.TemporaryDirectory(dir=case) as w:
                        work=Path(w)
                        try:rec=observation(a,name,entries,root,item,cnf,work)
                        except Exception as e:rec={'name':name,'result':'ERROR','verified':False,'eligible':False,'issue':type(e).__name__+': '+str(e)}
                        row['records'][name]=rec
                        print(item['gbd_hash'],name,rec['result'],rec.get('elapsed'),rec['verified'],rec.get('issue'),flush=True)
                        save(out/'results.json',doc)
                truths={r['result'] for r in row['records'].values() if r['verified']}
                if len(truths)>1:row['error']='contradictory independently verified results'
    doc['certification_passed']=len(doc['rows'])==4 and all(not row.get('error') and set(row['records'])==set(NAMES) and all(not r.get('issue') for r in row['records'].values()) for row in doc['rows'])
    save(out/'results.json',doc)
    require(doc['certification_passed'],'pilot has unresolved input or certification failures; evidence retained')

def aggregate(a):
    rows,_=pinned_rows();docs=[];allrows=[]
    for split in ('train','validation'):
        d=json.loads((a.directory/split/'results.json').read_text())
        expected=[r for r in rows if r['split']==split]
        require(d['harness_commit']==git_commit(Path.cwd()) and d['native_commit']==SPEC['native_commit'],'source pin')
        require(not d['final_data_accessed'] and [r['identity'] for r in d['rows']]==expected,'split identity')
        for r in d['rows']:
            if 'resolved' in r:
                pin=next(p for p in SPEC['rows'] if p['gbd_hash']==r['identity']['gbd_hash'])
                require(all(r['resolved'][k]==v for k,v in pin.items()),'input pin')
        docs.append(d);allrows.extend(d['rows'])
    complete=all(d['certification_passed'] for d in docs)
    metrics={}
    for split in ('train','validation','all'):
        selected=[r for r in allrows if split=='all' or r['identity']['split']==split]
        metrics[split]={n:{'solved':sum(r['records'].get(n,{}).get('eligible',False) for r in selected),'par2':sum(r['records'][n]['elapsed'] if r['records'].get(n,{}).get('eligible',False) else 2*SEC for r in selected)/len(selected),'errors':sum(bool(r['records'].get(n,{}).get('issue')) or n not in r['records'] for r in selected)} for n in NAMES}
    out={'certification_passed':complete,'metrics':metrics,'observations':sum(len(r['records']) for r in allrows),'rows':allrows,'environments':[d['environment'] for d in docs],'final_data_accessed':False,'general_sota_established':False,'promotion_authorized':False}
    save(a.output,out);print(json.dumps({k:v for k,v in out.items() if k!='rows'},indent=2))
    require(complete,'incomplete certification, metrics diagnostic only')

def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    r=sub.add_parser('run');r.add_argument('--split',choices=['train','validation'],required=True)
    for k in ('binary','native-root','drat-trim','lrat-check','veripb','output'):r.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True)
    a=p.parse_args();(run if a.command=='run' else aggregate)(a)
if __name__=='__main__':main()
