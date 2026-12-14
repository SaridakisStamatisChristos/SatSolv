#!/usr/bin/env python3
"""Independent integrated-modernization truth, model, proof and input checks."""
import argparse,gzip,json,lzma,random,tempfile,shutil
from pathlib import Path
import benchmark
from exhaustive_check import truth,write_cnf
from proof_formats import verify_native_unsat
from x_compact_check import pigeon
from x_resolve import require,save
FEATURES=('retention','chrono','reuse','vmtf','rephase','locality','preprocess','inprocess','minimize','shrink')
PLAIN=['--legacy','--no-congruence',*[x for f in FEATURES for x in ('--modern-feature',f)]]
def main():
    p=argparse.ArgumentParser()
    for f in ('binary','drat-trim','lrat-check','output'):p.add_argument('--'+f,type=lambda s:Path(s).resolve(),required=True)
    p.add_argument('--cases',type=int,default=128);p.add_argument('--sanitizer',action='store_true')
    p.add_argument('--compression',action='store_true')
    a=p.parse_args();rows=[];rng=random.Random(0x4d4f4445)
    memory=0 if a.sanitizer else 4*1024**3
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        checker=Path(__file__).resolve().parent/'check_model.py'
        def run(path,expected,flags,label):
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.binary),str(path),'--proof',str(proof),'--stats-json',str(stats),*flags],60,memory)
            st={};detail={}
            try:
                require(not r['timed_out'] and not r['crashed'] and r['exit_code']==(10 if expected else 20),f'{label}: wrong result {r}')
                st=json.loads(stats.read_text());require(st['proof_bytes']==proof.stat().st_size,'proof accounting')
                if expected:ok,detail=benchmark.verify_sat(checker,cnf,r['stdout'],root)
                else:ok,detail=verify_native_unsat(a.drat_trim,a.lrat_check,cnf,proof,120,st,st.get('hybrid_route')==1)
                require(ok,f'{label}: certificate failed {detail}')
            except Exception:
                failure=a.output.parent/'modern-failure';failure.mkdir(parents=True,exist_ok=True)
                for source,name in ((cnf,'original.cnf'),(proof,'proof'),(stats,'stats.json')):
                    if source.is_file():shutil.copyfile(source,failure/name)
                (failure/'failure.json').write_text(json.dumps(dict(label=label,flags=flags,expected=expected,run=r,stats=st,verification=detail),indent=2,default=str))
                raise
            rows.append(dict(label=label,flags=flags,sat=expected,stats=st,verified=True))
            return st
        fixtures=[(0,[]),(0,[[]]),(3,[[1,2],[1,2,3],[-1,2,3],[-3,1]]),
                  (2,[[1,2],[1,-2],[-1,2],[-1,-2]])]
        for i in range(a.cases):
            n=rng.randint(1,9);cs=[]
            for _ in range(rng.randint(0,5*n)):
                cs.append([rng.choice((-1,1))*rng.randint(1,n) for _ in range(rng.randint(0 if i%5==0 else 1,5))])
            fixtures.append((n,cs))
        for i,(n,cs) in enumerate(fixtures):
            write_cnf(cnf,n,cs);expected=truth(n,cs)
            for mode in ([],['--modern'],PLAIN):
                run(cnf,expected,[*mode,'--seed',str(1+i%3)],'small-'+str(i))
        if not a.sanitizer:
            for schedule in ('linear','sqrt','linear3000'):
                n,cs=pigeon(7);write_cnf(cnf,n,cs)
                flags=[*PLAIN,'--no-modern-feature','preprocess','--modern-reduction',schedule,
                    '--modern-inprocess-interval','20','--modern-rephase-interval','10','--modern-chrono-gap','1']
                st=run(cnf,False,flags,'search-'+schedule)
                require(st['vmtf_decisions']>0,'focused order not exercised')
            write_cnf(cnf,200001,[[1,2],[1,2,4],[-1,2,3],[-3,5]])
            st=run(cnf,True,['--legacy','--no-congruence','--modern-feature','preprocess'],'wide')
            require(st['preprocess_workspace']>0 and st['eliminated_variables']>0 and st['preprocess_ssr']>0,'large-regime preprocessing')
            for n,cs,expected in [(3,[[1,2],[-1,3]],True),(2,[[1,2],[1,-2],[-1,2],[-1,-2]],False)]:
                write_cnf(cnf,n,cs)
                st=run(cnf,expected,['--modern','--threads','3'],'portfolio')
                require(st['portfolio_threads']==3 and st['portfolio_worker_errors']==0,'portfolio execution')
            if a.compression:
                for n,cs,expected in [(3,[[1,2],[-1,3]],True),(2,[[1,2],[1,-2],[-1,2],[-1,-2]],False)]:
                    write_cnf(cnf,n,cs);raw=cnf.read_bytes()
                    for ext,compress in (('gz',gzip.compress),('xz',lzma.compress)):
                        z=root/('input.cnf.'+ext);z.write_bytes(compress(raw))
                        run(z,expected,['--modern'],'compressed-'+ext)
                        z.write_bytes(compress(raw[:len(raw)//2])+compress(raw[len(raw)//2:]))
                        run(z,expected,[],'concatenated-'+ext)
                        z.write_bytes(compress(raw)[:-5])
                        r=benchmark.run_cmd([str(a.binary),str(z)],20,memory)
                        require(r['exit_code']==2,'truncated compressed stream accepted')
                        z.write_bytes(compress(raw));before=z.read_bytes()
                        r=benchmark.run_cmd([str(a.binary),str(z),'--proof',str(z)],20,memory)
                        require(r['exit_code']==2 and z.read_bytes()==before,'compressed input alias')
    save(a.output,dict(commit=benchmark.git_commit(Path.cwd()),certified=len(rows),rows=rows,passed=True,final_data_accessed=False))
    print('PASS independently certified modern/default/portfolio/compression observations',len(rows),flush=True)
if __name__=='__main__':main()
