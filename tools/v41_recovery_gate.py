#!/usr/bin/env python3
"""v41 fixed-work attribution and frozen-corpus screening. No auto-promotion."""
import argparse,hashlib,json,math,re,statistics
from pathlib import Path
from current_v19_gate import retention, eligible, require
from mixed_campaign import validate_record
from v41_fixed_patch import CAP, INSERT
V22='1b5fe321df884a8948bf0796f96dd946a70ca9f0'
KISSAT='8af8e56f174b778aef3aa45af9f739b2a5f492c2'
DEV='7ef151bdfce7cd0344e27643446f2509823b43432a64292661a6de86ceb26a53'
HOT='--experimental-specialized-hotpath'
TICK='--experimental-walk-tick-trigger'
RED='--experimental-walk-reduced'
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def read(p):return json.loads(Path(p).read_text())
def write(p,x):
    p=Path(p);p.parent.mkdir(parents=True,exist_ok=True)
    p.write_text(json.dumps(x,indent=2,sort_keys=True)+'\n')
def arms(base,commit,binary='',v22='',kissat='',fixed=False):
    if fixed:base=base+['--walk-budget','0']
    def native(name,extra=(),path=binary,pin=commit):
        return {'name':name,'kind':'satsolv','binary':path,'source_commit':pin,'flags':base+list(extra)}
    control=native('control',path=v22,pin=V22)
    plain=native('plain')
    if fixed:return [control,plain,native('candidate',[HOT])]
    return [control,plain,native('specialized',[HOT]),native('tick',[HOT,TICK]),
            native('reduced',[HOT,RED]),native('candidate',[HOT,TICK,RED]),
            {'name':'kissat','kind':'kissat','binary':kissat,'source_commit':KISSAT,'flags':[]}]
def corpus(a):
    b=read(a.baseline);require(sha(a.manifest)==DEV==b['manifest_sha256'],'manifest pin')
    require(b['source_commit']=='6fc20a222624403506035fe04a64a0908da65944' and b['qualification_run']==46977561360 and len(set(b['solved_instances']))==16,'historical pin')
    items=read(a.manifest)['instances'];require(len(items)==30 and len({c['name'] for c in items})==30,'corpus')
    return items,b
def prepare(a):
    items,b=corpus(a);require(0<=a.shard<6,'shard')
    items=items[a.shard::6]
    require(not a.shard_manifest.exists() and not a.config.exists(),'overwrite')
    a.shard_manifest.write_text(json.dumps({'count':len(items),'instances':items}))
    base=b['flags']+['--experimental-quotient-reach']
    write(a.config,{'manifest_sha256':sha(a.shard_manifest),'instance_count':len(items),
        'arms':arms(base,a.commit,str(a.binary.resolve()),str(a.v22.resolve()),str(a.kissat.resolve()) if a.kissat else '',a.fixed)})
def validate_shard(a,b,subset,d,shard,repeat,fixed,arm_builder=arms):
    pins=d['pins'];env=d['environment'];actual=pins['config']['arms']
    expected=arm_builder(b['flags']+['--experimental-quotient-reach'],a.commit,fixed=fixed)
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
def competitive(a,items,b):
    rows=[];envs={}
    for shard in range(6):
        part,env=validate_shard(a,b,items[shard::6],read(a.directory/f'v41-result-{shard}.json'),shard,0,False)
        rows+=part;envs[str(shard)]=env
    require(len(rows)==30 and len({r['instance'] for r in rows})==30,'coverage')
    names=list(rows[0]['solvers'])
    metrics={n:{'solved':sum(eligible(r['solvers'][n]) for r in rows),'par2':sum(r['solvers'][n]['elapsed'] if eligible(r['solvers'][n]) else 120 for r in rows)/30} for n in names}
    comparisons={}
    for n in names:
        if n in ('control','kissat'):continue
        gate=retention({r['instance']:{'candidate':r['solvers'][n],'kissat':r['solvers']['kissat']} for r in rows},b)
        gate['paired_control_losses']=[r['instance'] for r in rows if eligible(r['solvers']['control']) and not eligible(r['solvers'][n])]
        gate['paired_control_gains']=[r['instance'] for r in rows if not eligible(r['solvers']['control']) and eligible(r['solvers'][n])]
        gate['eligible_for_confirmation']=gate['successor_gate'] and gate['strict_kissat_numerical_superiority'] and not gate['paired_control_losses'] and metrics[n]['par2']<=metrics['control']['par2']
        comparisons[n]=gate
    return {'metrics':metrics,'comparisons':comparisons,'shards':envs,'promotion_authorized':False}
def trajectory(rec):
    if rec['timed_out'] or rec['crashed'] or not rec.get('stats'):return None
    s=rec['stats'];keys=('conflicts','decisions','propagations','restarts','learnt_clauses','deleted_learnt_clauses','proof_bytes')
    if any(k not in s for k in keys):return None
    if rec['result']=='UNKNOWN' and s['conflicts']!=CAP:return None
    if rec['result'] not in ('SAT','UNSAT','UNKNOWN'):return None
    return (rec['result'],*(s[k] for k in keys),rec['proof_sha256'],tuple(l for l in rec['stdout'].splitlines() if l.startswith('v ')))
def fixed(a,items,b):
    pairs=[];envs={};patches={}
    for shard in range(6):
        identity=None
        for arm,pin in [('v22',V22),('current',a.commit)]:
            p=read(a.directory/f'fixed-{arm}-pin-{shard}.json')
            require(p['source_commit']==pin and p['cap']==CAP and p['insertion_sha256']==hashlib.sha256(INSERT.encode()).hexdigest(),'diagnostic patch pin')
            require(all(re.fullmatch(r'[0-9a-f]{64}',p[k]) for k in ('original_sha256','patched_sha256')) and p['original_sha256']!=p['patched_sha256'],'patch bytes')
            require(arm not in patches or patches[arm]==p,'source patch drift across shards');patches[arm]=p
        for repeat in range(3):
            part,env=validate_shard(a,b,items[shard::6],read(a.directory/f'fixed-result-{shard}-{repeat}.json'),shard,repeat,True)
            signature={'env':{k:v for k,v in env['env'].items() if k!='order_offset'},'binaries':env['binaries'],'checkers':env['checkers']}
            require(identity is None or signature==identity,'repeat drift');identity=signature
            envs[str(shard)]=identity
            for row in part:
                recs=row['solvers'];base=trajectory(recs['control'])
                for n in ('plain','candidate'):
                    other=trajectory(recs[n]);match=base is not None and base==other
                    pairs.append({'shard':shard,'repeat':repeat,'instance':row['instance'],'arm':n,'matched':match,
                        'control_result':recs['control']['result'],'result':recs[n]['result'],
                        'control_conflicts':(recs['control'].get('stats') or {}).get('conflicts'),'conflicts':(recs[n].get('stats') or {}).get('conflicts'),
                        'control_seconds':recs['control']['elapsed'],'seconds':recs[n]['elapsed'],
                        'speedup':recs['control']['elapsed']/max(recs[n]['elapsed'],1e-12) if match else None})
    require(len(pairs)==180,'fixed pair coverage')
    summary={}
    for n in ('plain','candidate'):
        pp=[p for p in pairs if p['arm']==n];matched=[p for p in pp if p['matched']]
        ratios=[p['speedup'] for p in matched if p['control_conflicts']==CAP and p['control_seconds']>=0.1]
        summary[n]={'matched':len(matched),'total':len(pp),'cap_matched':len(ratios),'median_cap_speedup':statistics.median(ratios) if ratios else None,'all_matched':len(matched)==len(pp)}
    return {'fixed_work':summary,'pairs':pairs,'patches':patches,'shards':envs,'promotion_authorized':False}
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    for command in ('prepare','aggregate'):
        q=sub.add_parser(command)
        q.add_argument('--manifest',type=Path,required=True);q.add_argument('--baseline',type=Path,required=True);q.add_argument('--commit',required=True);q.add_argument('--fixed',action='store_true')
        if command=='prepare':
            q.add_argument('--shard',type=int,required=True)
            for k in ('binary','v22','shard-manifest','config'):q.add_argument('--'+k,type=Path,required=True)
            q.add_argument('--kissat',type=Path)
        else:
            q.add_argument('--directory',type=Path,required=True);q.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    if a.command=='prepare':prepare(a);return
    items,b=corpus(a);out=fixed(a,items,b) if a.fixed else competitive(a,items,b)
    write(a.output,out);print(json.dumps({k:v for k,v in out.items() if k not in ('shards','pairs','patches')},indent=2))
if __name__=='__main__':main()
