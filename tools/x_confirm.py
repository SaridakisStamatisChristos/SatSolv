#!/usr/bin/env python3
"""Two preregistered seed-1 repeats of three paired arms; no promotion."""
import argparse,hashlib,json,re
from pathlib import Path
from v41_recovery_gate import KISSAT,HOT,TICK,RED,corpus,sha,read,write,require,eligible
from mixed_campaign import validate_record

BASE='94c4997325d4111d65baf03d5f567bee050946b6'
OFF='--experimental-x-no-feedback'
def arms(flags,commit,binary='',kissat=''):
    def native(name,extra):
        return {'name':name,'kind':'satsolv','binary':binary,'source_commit':commit,'flags':flags+extra}
    return [native('candidate',[]),native('control',[OFF]),{'name':'kissat','kind':'kissat','binary':kissat,'source_commit':KISSAT,'flags':[]}]
def contract(a):
    items,v19=corpus(a);x=read(a.x_baseline)
    required=set(v19['solved_instances'])|{'stb_792_333.apx_1_DS-ST.cnf'}
    require(len(required)==17 and required<={r['name'] for r in items},'retention set')
    flags=v19['flags']+['--experimental-quotient-reach',HOT,TICK,RED,'--experimental-x-cooperate']
    require(x['flags']==flags and x['metrics']['cooperate']['solved']==17 and x['run_id']==49135166547,'baseline pin')
    return items,required,flags
def prepare(a):
    items,required,flags=contract(a);require(0<=a.shard<6,'shard')
    items=items[a.shard::6]
    require(not a.shard_manifest.exists() and not a.config.exists(),'overwrite')
    a.shard_manifest.write_text(json.dumps({'count':len(items),'instances':items}))
    write(a.config,{'manifest_sha256':sha(a.shard_manifest),'instance_count':len(items),'arms':arms(flags,a.commit,str(a.binary.resolve()),str(a.kissat.resolve()))})
def validate(a,subset,flags,shard,repeat,d):
    pins=d['pins'];env=d['environment'];actual=pins['config']['arms'];expected=arms(flags,a.commit);names=[x['name'] for x in expected]
    require(d['certification']['passed'] and not d['certification']['violations'],'certification')
    require(pins['harness_commit']==a.commit and pins['proof_contract']=='explicit-mixed-v1','harness')
    digest=hashlib.sha256(json.dumps({'count':len(subset),'instances':subset}).encode()).hexdigest()
    require(digest==pins['manifest_sha256']==pins['config']['manifest_sha256'] and pins['config']['instance_count']==len(subset),'manifest')
    require((env['solver_seconds'],env['proof_seconds'],env['memory_gib'],env['seed'],env['order_offset'])==(60,300,4,1,shard+3*repeat),'resource contract')
    require(len(actual)==len(expected),'arms')
    for x,y in zip(actual,expected):
        require(all(x[k]==y[k] for k in ('name','kind','source_commit','flags')),'arm pin')
        require(re.fullmatch(r'[0-9a-f]{64}',x['binary_sha256']),'binary hash')
    require(actual[0]['binary_sha256']==actual[1]['binary_sha256'],'same native binary')
    require(all(re.fullmatch(r'[0-9a-f]{64}',pins[k]) for k in ('drat_trim_sha256','lrat_check_sha256')),'checker hashes')
    require(len(d['rows'])==len(subset),'coverage')
    for i,(row,item) in enumerate(zip(d['rows'],subset)):
        require((row['instance'],row['sha256'],row['expected'])==(item['name'],item['sha256'],item['expected']),'case identity')
        require(set(row['solvers'])==set(names),'arm coverage')
        off=i+shard+3*repeat;rot=off%len(names);order=names[rot:]+names[:rot]
        if (off//len(names))%2:order.reverse()
        require(row['execution_order']==order,'execution order')
        for arm in expected:
            rec=row['solvers'][arm['name']]
            require(rec['kind']==arm['kind'] and validate_record(rec,item['expected']) is None,'invalid solver result')
            if rec['result']=='UNSAT':
                fmt=rec['verification']['proof_format'];require(fmt in ('drat','lrat'),'proof format')
                if fmt=='lrat':require(arm['kind']=='satsolv' and rec['stats']['proof_format']=='lrat' and rec['stats']['parity_refuted']==1 and rec['stats']['conflicts']==0,'LRAT provenance')
            if not rec['timed_out'] and (arm['kind']=='satsolv' or rec['result']=='UNSAT'):
                require(re.fullmatch(r'[0-9a-f]{64}',rec.get('proof_sha256') or ''),'proof digest')
            if arm['kind']=='satsolv' and rec.get('stats'):
                st=rec['stats'];require(st['walk_work']<=250000000 and st['walk_attempts']<=8,'work cap')
                if arm['name']=='control':require(st['x_feedback']==st['x_feedback_variables']==0,'ablation leakage')
    return d['rows'],{'env':env,'binaries':[x['binary_sha256'] for x in actual],'checkers':[pins['drat_trim_sha256'],pins['lrat_check_sha256']]}
def aggregate(a):
    items,required,flags=contract(a);results=[];activity=[]
    for repeat in range(2):
        rows=[];envs={}
        for shard in range(6):
            part,env=validate(a,items[shard::6],flags,shard,repeat,read(a.directory/f'confirm-{repeat}-{shard}.json'))
            rows+=part;envs[str(shard)]=env
        require(len(rows)==30 and len({r['instance'] for r in rows})==30,'coverage')
        metrics={};solves={}
        for n,key in (('cooperate','candidate'),('no_feedback','control'),('kissat','kissat')):
            solves[n]={r['instance'] for r in rows if eligible(r['solvers'][key])}
            metrics[n]={'solved':len(solves[n]),'par2':sum(r['solvers'][key]['elapsed'] if eligible(r['solvers'][key]) else 120 for r in rows)/30}
        gates={n:{'required_losses':sorted(required-solves[n]),'strict_kissat':metrics[n]['solved']>metrics['kissat']['solved'] and metrics[n]['par2']<metrics['kissat']['par2']} for n in ('cooperate','no_feedback')}
        for n,g in gates.items():g['pass']=not g['required_losses'] and g['strict_kissat']
        results.append({'repeat':repeat,'metrics':metrics,'gates':gates,'feedback_only':sorted(solves['cooperate']-solves['no_feedback']),'ablation_only':sorted(solves['no_feedback']-solves['cooperate']),'environments':envs})
        for row in rows:
            activity.append({'repeat':repeat,'instance':row['instance'],'arms':{n:{'result':r['result'],'elapsed':r['elapsed'],'eligible':eligible(r),'stats':{k:v for k,v in (r.get('stats') or {}).items() if k.startswith(('x_','walk_','profile_')) or k in ('conflicts','decisions','propagations','restarts')}} for n,r in ((label,row['solvers'][key]) for label,key in (('cooperate','candidate'),('no_feedback','control'),('kissat','kissat')))}})
    out={'baseline_commit':BASE,'repeats':results,'activity':activity,'required':sorted(required),'confirmation_passed':all(r['gates']['cooperate']['pass'] for r in results),'promotion_authorized':False,'general_sota_established':False}
    write(a.output,out)
    print(json.dumps({k:v for k,v in out.items() if k!='activity'},indent=2))
    require(out['confirmation_passed'],'cooperation repeat gate failed (evidence retained)')
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    for command in ('prepare','aggregate'):
        q=sub.add_parser(command)
        for k in ('manifest','baseline','x-baseline'):q.add_argument('--'+k,type=Path,required=True)
        q.add_argument('--commit',required=True)
        if command=='prepare':
            q.add_argument('--shard',type=int,required=True)
            for k in ('binary','kissat','shard-manifest','config'):q.add_argument('--'+k,type=Path,required=True)
        else:
            q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    a=p.parse_args();(prepare if a.command=='prepare' else aggregate)(a)
if __name__=='__main__':main()
