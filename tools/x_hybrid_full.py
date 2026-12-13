#!/usr/bin/env python3
"""Full 30-case paired hybrid qualification. No post-hoc replacement."""
import argparse,hashlib,json,re
from pathlib import Path
from x_confirm import contract
from v41_recovery_gate import sha,read,write,require,eligible
from mixed_campaign import validate_record
from proof_formats import lrat_authorized

CASES={'DivS_568_11.cnf.sanitized.cnf','stb_792_333.apx_1_DS-ST.cnf','SCPC-800-43.cnf','rbsat-v760c43649gyes10.cnf','clqcolor-08-06-07.shuffled-as.sat05-1257.cnf','brent_69_0.05.cnf'}
GAP=['--x-walk-decision-gap','131072']
def subset(a):
    return contract(a)
def arms(flags,commit,binary=''):
    return [{'name':n,'kind':'satsolv','binary':binary,'source_commit':commit,'flags':opts} for n,opts in (('control',flags+GAP+['--x-proof-byte-cap','2147483648']),('candidate',['--experimental-x-hybrid']))]
def prepare(a):
    rows,required,flags=subset(a);require(0<=a.shard<6,'shard')
    rows=rows[a.shard::6];require(not a.shard_manifest.exists() and not a.config.exists(),'overwrite')
    a.shard_manifest.write_text(json.dumps({'count':len(rows),'instances':rows}))
    write(a.config,{'manifest_sha256':sha(a.shard_manifest),'instance_count':len(rows),'arms':arms(flags,a.commit,str(a.binary.resolve()))})
def validate(a,expected,flags,shard,d):
    pins=d['pins'];env=d['environment'];actual=pins['config']['arms'];want=arms(flags,a.commit);names=[x['name'] for x in want]
    require(d['certification']['passed'] and not d['certification']['violations'],'certificate gate')
    require(pins['harness_commit']==a.commit and pins['proof_contract']=='explicit-mixed-v1','source pin')
    digest=hashlib.sha256(json.dumps({'count':len(expected),'instances':expected}).encode()).hexdigest()
    require(digest==pins['manifest_sha256']==pins['config']['manifest_sha256'] and pins['config']['instance_count']==len(expected),'manifest')
    require((env['solver_seconds'],env['proof_seconds'],env['memory_gib'],env['seed'],env['order_offset'])==(60,300,4,1,shard),'resources')
    require(len(actual)==2 and len({x['binary_sha256'] for x in actual})==1,'same binary')
    for x,y in zip(actual,want):
        require(all(x[k]==y[k] for k in ('name','kind','source_commit','flags')),'arm pin')
        require(re.fullmatch(r'[0-9a-f]{64}',x['binary_sha256']),'binary hash')
    require(all(re.fullmatch(r'[0-9a-f]{64}',pins[k]) for k in ('drat_trim_sha256','lrat_check_sha256')),'checker hashes')
    require(len(d['rows'])==len(expected),'coverage')
    for i,(r,item) in enumerate(zip(d['rows'],expected)):
        require((r['instance'],r['sha256'],r['expected'])==(item['name'],item['sha256'],item['expected']),'case identity')
        off=i+shard;rot=off%2;order=names[rot:]+names[:rot]
        if (off//2)%2:order.reverse()
        require(r['execution_order']==order and set(r['solvers'])==set(names),'order and coverage')
        for n,v in r['solvers'].items():
            require(v['kind']=='satsolv' and validate_record(v,item['expected']) is None,'invalid solver result')
            if v['result']=='UNSAT':
                fmt=v['verification']['proof_format'];require(fmt in ('drat','lrat'),'proof format')
                if fmt=='lrat':require(lrat_authorized(next(x['flags'] for x in want if x['name']==n),v['stats']) and v['stats']['proof_format']=='lrat' and v['stats']['parity_refuted']==1 and v['stats']['conflicts']==0,'LRAT provenance')
            if not v['timed_out']:require(re.fullmatch(r'[0-9a-f]{64}',v.get('proof_sha256') or ''),'proof hash')
            if v.get('stats'):
                st=v['stats'];require(st['walk_work']<=250000000 and st['walk_attempts']<=8,'work bound')
                require(st['proof_bytes']<=2147483648,'proof byte ceiling')
                if n=='control':require(st['hybrid_route']==0 and st['compact_path']==0,'control route')
                else:require(st['hybrid_route'] in (1,2) and st['compact_path']==(st['hybrid_route']==2),'hybrid route')
    return d['rows'],env
def aggregate(a):
    items,required,flags=subset(a);rows=[];envs={}
    for shard in range(6):
        part,env=validate(a,items[shard::6],flags,shard,read(a.directory/f'schedule-{shard}.json'));rows+=part;envs[str(shard)]=env
    require(len(rows)==30 and len({r['instance'] for r in rows})==30,'full coverage')
    solves={n:{r['instance'] for r in rows if eligible(r['solvers'][n])} for n in ('control','candidate')}
    metrics={n:{'solved':len(solves[n]),'par2':sum(r['solvers'][n]['elapsed'] if eligible(r['solvers'][n]) else 120 for r in rows)/30} for n in solves}
    gates={'retention':required<=solves['candidate'],'no_paired_losses':solves['control']<=solves['candidate'],'par2_within_5pct':metrics['candidate']['par2']<=1.05*metrics['control']['par2']}
    out={'metrics':metrics,'gates':gates,'required_losses':sorted(required-solves['candidate']),'paired_losses':sorted(solves['control']-solves['candidate']),'hybrid_screen_passed':all(gates.values()),'promotion_authorized':False,'environments':envs,'rows':[{'instance':r['instance'],'solvers':{n:{'result':v['result'],'elapsed':v['elapsed'],'verified':v['verified'],'stats':{k:x for k,x in (v.get('stats') or {}).items() if k.startswith(('walk_','x_','compact_','hybrid_','proof_budget_')) or k in ('conflicts','decisions','propagations')}} for n,v in r['solvers'].items()}} for r in rows]}
    write(a.output,out);print(json.dumps({k:v for k,v in out.items() if k not in ('rows','environments')},indent=2))
    require(out['hybrid_screen_passed'],'full hybrid screen failed; preserve negative evidence')
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    for command in ('prepare','aggregate'):
        q=sub.add_parser(command)
        for k in ('manifest','baseline','x-baseline'):q.add_argument('--'+k,type=Path,required=True)
        q.add_argument('--commit',required=True)
        if command=='prepare':
            q.add_argument('--shard',type=int,required=True)
            for k in ('binary','shard-manifest','config'):q.add_argument('--'+k,type=Path,required=True)
        else:
            q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    a=p.parse_args();(prepare if a.command=='prepare' else aggregate)(a)
if __name__=='__main__':main()
