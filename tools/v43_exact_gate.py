#!/usr/bin/env python3
"""Exact v41 paired comparison; no promotion from a single screening run."""
import argparse,json
from pathlib import Path
from v41_recovery_gate import (V22,KISSAT,HOT,TICK,RED,corpus,validate_shard,sha,read,write,
    require,eligible,retention)
V41='1e0d54d5cb8496b3df12dcc5ab7c331c454c5cd9'
DIRECT='--experimental-exact-cover'
GUIDED='--experimental-exact-cover-guided'

def arms(base,commit,binary='',v22='',v41='',kissat='',fixed=False):
    require(not fixed,'no fixed-work variant')
    hybrid=base+[HOT,TICK,RED]
    def native(name,flags,path=binary,pin=commit):
        return {'name':name,'kind':'satsolv','binary':path,'source_commit':pin,'flags':flags}
    return [native('control',hybrid,v41,V41),native('v22',base,v22,V22),
            native('plain',hybrid),native('candidate',hybrid+[DIRECT]),
            native('guided',hybrid+[GUIDED]),
            {'name':'kissat','kind':'kissat','binary':kissat,'source_commit':KISSAT,'flags':[]}]
def prepare(a):
    items,b=corpus(a);require(0<=a.shard<6,'shard')
    items=items[a.shard::6]
    require(not a.shard_manifest.exists() and not a.config.exists(),'overwrite')
    a.shard_manifest.write_text(json.dumps({'count':len(items),'instances':items}))
    base=b['flags']+['--experimental-quotient-reach']
    write(a.config,{'manifest_sha256':sha(a.shard_manifest),'instance_count':len(items),
        'arms':arms(base,a.commit,str(a.binary.resolve()),str(a.v22.resolve()),str(a.v41.resolve()),str(a.kissat.resolve()))})
def aggregate(a):
    items,b=corpus(a);rows=[];envs={}
    for shard in range(6):
        part,env=validate_shard(a,b,items[shard::6],read(a.directory/f'v43-result-{shard}.json'),shard,0,False,arm_builder=arms)
        rows+=part;envs[str(shard)]=env
    require(len(rows)==30 and len({r['instance'] for r in rows})==30,'coverage')
    names=list(rows[0]['solvers'])
    metrics={n:{'solved':sum(eligible(r['solvers'][n]) for r in rows),
                'par2':sum(r['solvers'][n]['elapsed'] if eligible(r['solvers'][n]) else 120 for r in rows)/30} for n in names}
    comparisons={}
    for n in ('plain','candidate','guided'):
        gate=retention({r['instance']:{'candidate':r['solvers'][n],'kissat':r['solvers']['kissat']} for r in rows},b)
        gate['paired_control_losses']=[r['instance'] for r in rows if eligible(r['solvers']['control']) and not eligible(r['solvers'][n])]
        gate['paired_control_gains']=[r['instance'] for r in rows if not eligible(r['solvers']['control']) and eligible(r['solvers'][n])]
        gate['paired_v22_losses']=[r['instance'] for r in rows if eligible(r['solvers']['v22']) and not eligible(r['solvers'][n])]
        gate['eligible_for_confirmation']=gate['successor_gate'] and gate['strict_kissat_numerical_superiority'] and not gate['paired_control_losses'] and not gate['paired_v22_losses'] and metrics[n]['par2']<=min(metrics['control']['par2'],metrics['v22']['par2'])
        comparisons[n]=gate
    activity=[]
    for row in rows:
        recs=row['solvers']
        native={}
        for name in ('control','v22','plain','candidate','guided'):
            rec=recs[name];stats=rec.get('stats') or {}
            if name in ('candidate','guided') and stats:
                require(stats['exact_hint_work']<=stats['exact_work']<=stats['walk_work']<=250000000,'shared work cap')
                if name=='candidate':require(stats['exact_hint_work']==stats['exact_hint_found']==stats['exact_restricted_found']==0,'direct lane')
                if stats['exact_found']:require(stats['exact_eligible']==1 and stats['exact_min_uncovered']==0 and stats['walk_found']==1 and rec['result']=='SAT' and rec['verified'],'structural acceptance')
                if stats['exact_exhausted']:require(row['expected']=='UNSAT' and not stats['exact_found'],'invalid exhaustive diagnostic')
                if stats['exact_hint_found'] or stats['exact_restricted_found']:require(stats['exact_found']==1,'origin telemetry')
            native[name]={'result':rec['result'],'elapsed':rec['elapsed'],'has_stats':bool(stats),
                          'stats':{k:v for k,v in stats.items() if k.startswith(('exact_','walk_')) or k in ('conflicts','decisions','propagations')}}
        activity.append({'instance':row['instance'],'expected':row['expected'],'native':native})
    out={'metrics':metrics,'comparisons':comparisons,'activity':activity,'shards':envs,'promotion_authorized':False}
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
