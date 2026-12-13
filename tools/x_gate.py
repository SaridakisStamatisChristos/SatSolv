#!/usr/bin/env python3
"""SatSolv-X paired singleton screen. Never authorizes promotion."""
import argparse,hashlib,json,re
from pathlib import Path
from v41_recovery_gate import V22,KISSAT,HOT,TICK,RED,corpus,sha,read,write,require,eligible,retention
from mixed_campaign import validate_record

V41='1e0d54d5cb8496b3df12dcc5ab7c331c454c5cd9'
POLICIES={'candidate':'--experimental-x-restarts','branch':'--experimental-x-branch','cooperate':'--experimental-x-cooperate','retention':'--experimental-x-retention','inprocess':'--experimental-x-inprocess'}
def arms(base,commit,binary='',v22='',v41='',kissat=''):
    hybrid=base+[HOT,TICK,RED]
    def native(name,flags,path=binary,pin=commit):
        return {'name':name,'kind':'satsolv','binary':path,'source_commit':pin,'flags':flags}
    return [native('control',hybrid,v41,V41),native('v22',base,v22,V22),native('plain',hybrid),*[native(n,hybrid+[f]) for n,f in POLICIES.items()],{'name':'kissat','kind':'kissat','binary':kissat,'source_commit':KISSAT,'flags':[]}]
def prepare(a):
    items,b=corpus(a);require(0<=a.shard<6,'shard')
    items=items[a.shard::6]
    require(not a.shard_manifest.exists() and not a.config.exists(),'overwrite')
    a.shard_manifest.write_text(json.dumps({'count':len(items),'instances':items}))
    base=b['flags']+['--experimental-quotient-reach']
    write(a.config,{'manifest_sha256':sha(a.shard_manifest),'instance_count':len(items),'arms':arms(base,a.commit,str(a.binary.resolve()),str(a.v22.resolve()),str(a.v41.resolve()),str(a.kissat.resolve()))})

def validate_shard(a,b,subset,d,shard,repeat):
    pins=d['pins'];env=d['environment'];actual=pins['config']['arms']
    expected=arms(b['flags']+['--experimental-quotient-reach'],a.commit)
    names=[x['name'] for x in expected]
    require(d['certification']['passed'] and not d['certification']['violations'],'certification')
    require(pins['harness_commit']==a.commit and pins['proof_contract']=='explicit-mixed-v1','harness')
    digest=hashlib.sha256(json.dumps({'count':len(subset),'instances':subset}).encode()).hexdigest()
    require(digest==pins['manifest_sha256']==pins['config']['manifest_sha256'] and pins['config']['instance_count']==len(subset),'shard manifest')
    require((env['solver_seconds'],env['proof_seconds'],env['memory_gib'],env['seed'],env['order_offset'])==(60,300,4,1,shard+repeat),'resource contract')
    require(len(actual)==len(expected),'arms')
    for x,y in zip(actual,expected):
        require(all(x[k]==y[k] for k in ('name','kind','source_commit','flags')),'arm pin')
        require(re.fullmatch(r'[0-9a-f]{64}',x['binary_sha256']),'binary hash')
    require(len({x['binary_sha256'] for x in actual if x['source_commit']==a.commit})==1,'same candidate binary')
    require(all(re.fullmatch(r'[0-9a-f]{64}',pins[k]) for k in ('drat_trim_sha256','lrat_check_sha256')),'checker hashes')
    require(len(d['rows'])==len(subset),'coverage')
    for i,(row,item) in enumerate(zip(d['rows'],subset)):
        require((row['instance'],row['sha256'],row['expected'])==(item['name'],item['sha256'],item['expected']),'case identity')
        require(set(row['solvers'])==set(names),'arm coverage')
        off=i+shard+repeat;rot=off%len(names);order=names[rot:]+names[:rot]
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
    return d['rows'],{'env':env,'binaries':[x['binary_sha256'] for x in actual],'checkers':[pins['drat_trim_sha256'],pins['lrat_check_sha256']]}

def aggregate(a):
    items,b=corpus(a);rows=[];envs={}
    for shard in range(6):
        part,env=validate_shard(a,b,items[shard::6],read(a.directory/f'x-result-{shard}.json'),shard,0)
        rows+=part;envs[str(shard)]=env
    require(len(rows)==30 and len({r['instance'] for r in rows})==30,'coverage')
    names=list(rows[0]['solvers'])
    metrics={n:{'solved':sum(eligible(r['solvers'][n]) for r in rows),
                'par2':sum(r['solvers'][n]['elapsed'] if eligible(r['solvers'][n]) else 120 for r in rows)/30} for n in names}
    comparisons={}
    for n in ('plain',*POLICIES):
        gate=retention({r['instance']:{'candidate':r['solvers'][n],'kissat':r['solvers']['kissat']} for r in rows},b)
        for control in ('control','v22','plain'):
            gate[control+'_losses']=[r['instance'] for r in rows if eligible(r['solvers'][control]) and not eligible(r['solvers'][n])]
            gate[control+'_gains']=[r['instance'] for r in rows if not eligible(r['solvers'][control]) and eligible(r['solvers'][n])]
        gate['eligible_for_confirmation']=gate['successor_gate'] and gate['strict_kissat_numerical_superiority'] and not any(gate[x+'_losses'] for x in ('control','v22','plain')) and metrics[n]['par2']<=min(metrics[x]['par2'] for x in ('control','v22','plain'))
        comparisons[n]=gate
    activity=[]
    for row in rows:
        recs=row['solvers'];native={}
        for name in ('control','v22','plain',*POLICIES):
            rec=recs[name];stats=rec.get('stats') or {}
            if name in POLICIES and stats:
                require(stats['walk_work']<=250000000,'walk work')
                require(stats['walk_attempts']<=(8 if name=='cooperate' else 1),'walk count')
                if name!='cooperate':require(stats['x_feedback']==stats['x_feedback_variables']==0,'feedback isolation')
                if name!='retention':require(stats['x_utility_reductions']==0,'retention isolation')
                if name!='inprocess':require(stats['x_probe_backoffs']==0,'probe isolation')
            native[name]={'result':rec['result'],'elapsed':rec['elapsed'],'has_stats':bool(stats),'stats':{k:v for k,v in stats.items() if k.startswith(('x_','walk_','split_probe_')) or k in ('conflicts','decisions','propagations','restarts','proof_bytes','deleted_learnt_clauses')}}
        activity.append({'instance':row['instance'],'expected':row['expected'],'native':native})
    out={'metrics':metrics,'comparisons':comparisons,'activity':activity,'shards':envs,'promotion_authorized':False,'general_sota_established':False}
    write(a.output,out);print(json.dumps({k:v for k,v in out.items() if k not in ('activity','shards')},indent=2))
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    for command in ('prepare','aggregate'):
        q=sub.add_parser(command)
        q.add_argument('--manifest',type=Path,required=True);q.add_argument('--baseline',type=Path,required=True);q.add_argument('--commit',required=True)
        if command=='prepare':
            q.add_argument('--shard',type=int,required=True)
            for k in ('binary','v22','v41','kissat','shard-manifest','config'):q.add_argument('--'+k,type=Path,required=True)
        else:
            q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    if a.command=='prepare':prepare(a)
    else:aggregate(a)
if __name__=='__main__':main()
