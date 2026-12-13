#!/usr/bin/env python3
"""Build exact official 2026 entries and independently check tiny SAT/UNSAT fixtures.
No competition input is accessed. A missing proof adapter is not a verified solve.
"""
import argparse,hashlib,json,os,resource,subprocess,tarfile,tempfile
from pathlib import Path
import benchmark
from x_resolve import download,digest,require,save,ROOT

def run(cmd,cwd,seconds,log,limited=False):
    env={'PATH':os.environ['PATH'],'HOME':str(cwd),'LANG':'C','LC_ALL':'C','TMPDIR':str(cwd)}
    def limits():
        if limited:
            resource.setrlimit(resource.RLIMIT_AS,(4*1024**3,4*1024**3))
            resource.setrlimit(resource.RLIMIT_FSIZE,(64*1024**2,64*1024**2))
    with log.open('wb') as out:
        p=subprocess.run(['timeout','--kill-after=5s',str(seconds)+'s',*map(str,cmd)],cwd=cwd,env=env,stdout=out,stderr=subprocess.STDOUT if not limited else subprocess.PIPE,preexec_fn=limits)
    result={'exit_code':p.returncode,'log_sha256':digest(log),'log_bytes':log.stat().st_size}
    if limited:result['stderr']=(p.stderr or b'').decode(errors='replace')[-16384:]
    return result

def unpack(arc,commit,root):
    archive=root/(arc['author']+'.tar.xz')
    url='https://raw.githubusercontent.com/satcompetition/2026/'+commit+'/'+arc['path']
    info=download(url,archive,arc['bytes'])
    require(info['source_bytes']==arc['bytes'] and info['source_sha256']==arc['sha256'],'archive byte pin')
    git=hashlib.sha1();git.update(('blob '+str(arc['bytes'])+'\0').encode())
    with archive.open('rb') as f:
        for chunk in iter(lambda:f.read(1<<20),b''):git.update(chunk)
    require(git.hexdigest()==arc['git_blob'],'official Git blob')
    with tarfile.open(archive,'r:xz') as tar:
        members=tar.getmembers()
        require(len(members)<100000 and sum(m.size for m in members)<512*1024**2,'archive extraction cap')
        for m in members:
            require(Path(m.name).parts[0]==arc['author'],'archive root')
        # Official submissions may contain stale absolute generated links
        # from the authors' build hosts. Never materialize them. Record the
        # omission and require the unmodified official build to succeed.
        omitted=[]
        def safe(member,destination):
            try:return tarfile.data_filter(member,destination)
            except tarfile.FilterError as e:
                if not member.issym():raise
                omitted.append({'name':member.name,'linkname':member.linkname,'reason':type(e).__name__})
                return None
        tar.extractall(root,filter=safe)
    info['omitted_unsafe_symlinks']=omitted
    return info

def pigeon(p):
    h=p-1;v=lambda i,j:1+i*h+j
    rows=[[v(i,j) for j in range(h)] for i in range(p)]
    rows.extend([-v(i,j),-v(k,j)] for j in range(h) for i in range(p) for k in range(i+1,p))
    return 'p cnf '+str(p*h)+' '+str(len(rows))+'\n'+''.join(' '.join(map(str,row))+' 0\n' for row in rows)
def smoke(entry,root,out,drat,checker):
    name=entry['directory'];src=root/entry['author']/name/'src';dest=out/name;dest.mkdir()
    decl=(src.parent/'checker').read_text().strip().lower()
    scripts={}
    for script in ('build.sh','run.sh'):
        p=src/script;require(p.is_file() and p.stat().st_size<=65536,'entrypoint pin')
        scripts[script]={'sha256':digest(p),'text':p.read_text(errors='replace')}
    rec={'entry':entry,'checker_declaration':decl,'scripts':scripts,'status':'BUILD_FAILED','cases':[]}
    rec['build']=run(['bash','build.sh'],src,300,dest/'build.log')
    if rec['build']['exit_code']!=0:return rec
    rec['status']='SMOKE_FAILED'
    fixtures={'sat':('SAT','p cnf 3 3\n1 2 0\n-1 3 0\n-2 -3 0\n'),'unsat':('UNSAT',pigeon(4))}
    for label,(expected,data) in fixtures.items():
        work=dest/label;work.mkdir();cnf=work/'input.cnf';cnf.write_text(data)
        proof=work/'proof.out';log=work/'stdout.txt'
        case={'expected':expected,'cnf_sha256':digest(cnf)}
        case.update(run(['bash','run.sh',cnf,work],src,30,log,True))
        text=log.read_text(errors='replace')
        statuses=[line.strip() for line in text.splitlines() if line.startswith('s ')]
        want='s SATISFIABLE' if expected=='SAT' else 's UNSATISFIABLE'
        case['status_lines']=statuses
        case['verified']=False
        if statuses!=[want] or case['exit_code'] not in (0,10 if expected=='SAT' else 20):
            case['disposition']='INVALID_RESULT';rec['cases'].append(case);continue
        if expected=='SAT':
            ok,detail=benchmark.verify_sat(checker,cnf,text,work)
        elif not proof.is_file():
            ok,detail=False,{'error':'missing proof.out'}
        elif decl in ('drat','dpr','grat'):
            # Independent DRAT subset check only. No fallback claim for a
            # stronger proof format rejected by this checker.
            ok,detail=benchmark.verify_unsat(drat,cnf,proof,30)
        else:
            ok,detail=False,{'error':'unsupported declared proof adapter: '+decl}
        case.update(verified=ok,verification=detail,disposition='VERIFIED' if ok else ('CHECKER_BLOCKED' if expected=='UNSAT' and proof.is_file() and decl not in ('drat','dpr','grat') else 'UNVERIFIED'))
        if proof.is_file():case.update(proof_sha256=digest(proof),proof_bytes=proof.stat().st_size)
        rec['cases'].append(case)
    if all(c['verified'] for c in rec['cases']):rec['status']='SMOKE_VERIFIED'
    elif rec['cases'][0]['verified'] and rec['cases'][1]['disposition']=='CHECKER_BLOCKED':rec['status']='CHECKER_BLOCKED'
    return rec
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--drat-trim',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    checker=Path(__file__).resolve().parent/'check_model.py'
    pins=json.loads((ROOT/'x2026-comparators.json').read_text());result={'official_commit':pins['official_commit'],'entries':[],'archives':{},'performance_qualified':False}
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for arc in pins['archives']:
            try:result['archives'][arc['author']]=unpack(arc,pins['official_commit'],root)
            except Exception as e:result['archives'][arc['author']]={'status':'EXTRACTION_FAILED','error':type(e).__name__+': '+str(e)}
            save(out/'summary.json',result)
        for entry in pins['entries']:
            try:
                require('source_sha256' in result['archives'][entry['author']],'archive extraction failed')
                rec=smoke(entry,root,out,a.drat_trim.resolve(),checker)
            except Exception as e:rec={'entry':entry,'status':'ERROR','error':type(e).__name__+': '+str(e)}
            result['entries'].append(rec);save(out/'summary.json',result)
            print(entry['directory'],rec['status'],flush=True)
    result['all_smoke_verified']=all(r['status']=='SMOKE_VERIFIED' for r in result['entries'])
    save(out/'summary.json',result)
    # A blocked proof adapter is explicit evidence, not a fully green gate.
    require(result['all_smoke_verified'],'one or more modern comparator adapters remain unqualified')
if __name__=='__main__':main()
