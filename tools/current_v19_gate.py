#!/usr/bin/env python3
"""Current v19 vs external reference; no legacy solver runs."""
import argparse,hashlib,json
from pathlib import Path
from mixed_campaign import validate_record

def require(condition,message):
    if not condition: raise ValueError(message)

def eligible(record):
    return record['result'] in ('SAT','UNSAT') and record['verified'] and not record['timed_out'] and record['elapsed']<=60

def retention(rows,baseline):
    names=('candidate','kissat')
    summary={name:{'solved':sum(eligible(r[name]) for r in rows.values()),
                   'par2':sum(r[name]['elapsed'] if eligible(r[name]) else 120 for r in rows.values())/len(rows),
                   'lrat_solves':sum(eligible(r[name]) and r[name]['verification'].get('proof_format')=='lrat' for r in rows.values())}
             for name in names}
    solved={k for k,r in rows.items() if eligible(r['candidate'])}
    prior=set(baseline['solved_instances'])
    losses=sorted(prior-solved); gains=sorted(solved-prior)
    return {'summary':summary,'retention_gate':not losses and len(solved)>=16,'successor_gate':not losses and len(solved)>=17 and bool(gains),'losses':losses,'gains':gains,
            'historical_v19_par2':baseline['par2'],'historical_par2_delta':summary['candidate']['par2']-baseline['par2'],
            'paired_nonregression_established':False,
            'strict_kissat_numerical_superiority':summary['candidate']['solved']>summary['kissat']['solved'] and summary['candidate']['par2']<summary['kissat']['par2'],
            'general_sota_established':False}

def load_rows(manifest,baseline,directory,commit,solver_commit=None):
    # Normal qualification still requires candidate==harness commit.
    # Audit may rebuild the explicitly pinned qualified source.
    solver_commit=commit if solver_commit is None else solver_commit
    require(solver_commit==commit or solver_commit==baseline['source_commit'],'solver provenance')
    require(hashlib.sha256(manifest.read_bytes()).hexdigest()=='7ef151bdfce7cd0344e27643446f2509823b43432a64292661a6de86ceb26a53'==baseline['manifest_sha256'],'manifest pin')
    require(baseline['source_commit']=='6fc20a222624403506035fe04a64a0908da65944' and baseline['qualification_run']==46977561360,'baseline provenance')
    expected=json.loads(manifest.read_text())['instances'];rows={}
    require(len(expected)==30 and set(baseline['solved_instances'])==set(["ibm-2004-03-k70.cnf","rbsat-v760c43649gyes10.cnf","iso-ukn004.shuffled-as.sat05-3385.cnf","combined-crypto1-wff-seed-101-wffvars-500-cryptocplx-31-overlap-2.cnf","c499_gr_2pin_w6.shuffled.cnf","or_randxor_k3_n520_m520.cnf","vmpc_28.shuffled-as.sat05-1957.cnf","PRP_30_35.cnf","ferry8_ks99i.renamed-as.sat05-4005.cnf","rand_net70-40-10.shuffled.cnf","posixpath__joinrealpath_13.cnf","clqcolor-08-06-07.shuffled-as.sat05-1257.cnf","tseitin_d3_n10000.cnf","intervals7.cnf","DivS_568_11.cnf.sanitized.cnf","SCPC-800-43.cnf"]),'baseline roster')
    flags=["--experimental-target-phases","--search-warmup","1000000","--experimental-fast-core","--experimental-literal-cache","--experimental-parity-lrat","--experimental-parity-or-collapse","--experimental-parity-cardinality","--experimental-parity-sparse-hall","--experimental-local-walk","--experimental-split-probe"]
    require(baseline['flags']==flags,'profile pin')
    for i in range(6):
        d=json.loads((directory/f'sparse-hall-result-{i}.json').read_text())
        pins=d['pins'];env=d['environment'];arms=pins['config']['arms']
        require(d['certification']['passed'] and not d['certification']['violations'] and pins['harness_commit']==commit and pins['proof_contract']=='explicit-mixed-v1','certification/provenance')
        require(all(len(pins[k])==64 for k in ('drat_trim_sha256','lrat_check_sha256')),'checker pins')
        require((env['solver_seconds'],env['proof_seconds'],env['memory_gib'],env['seed'])==(60,300,4,1),'resource contract')
        require([x['name'] for x in arms]==['candidate','kissat'] and [x['kind'] for x in arms]==['satsolv','kissat'],'arm set')
        require(arms[0]['source_commit']==solver_commit and arms[1]['source_commit']=='8af8e56f174b778aef3aa45af9f739b2a5f492c2' and [x['flags'] for x in arms]==[flags,[]] and all(len(x['binary_sha256'])==64 for x in arms),'binary and flag pins')
        cases=expected[i::6]
        require([r['instance'] for r in d['rows']]==[c['name'] for c in cases],'shard order/coverage')
        for r,c in zip(d['rows'],cases):
            require(r['sha256']==c['sha256'] and r['expected']==c['expected'] and r['instance'] not in rows and set(r['solvers'])=={'candidate','kissat'},'instance identity')
            for name,x in r['solvers'].items():
                require(x['kind']==('satsolv' if name=='candidate' else 'kissat'),'record kind')
                require(validate_record(x,c['expected']) is None,'invalid solver record: '+r['instance']+' '+name)
                if x['result']=='UNSAT':
                    fmt=x['verification']['proof_format']
                    require(fmt in ('drat','lrat'),'proof format')
                    if fmt=='lrat':
                        require(name=='candidate' and x['stats']['proof_format']=='lrat' and x['stats']['parity_refuted']==1 and x['stats']['conflicts']==0,'LRAT provenance')
            rows[r['instance']]=r['solvers']
    require(len(rows)==30,'incomplete corpus')
    return rows

def main():
    p=argparse.ArgumentParser()
    for arg in ('manifest','baseline','directory','output'):p.add_argument('--'+arg,type=Path,required=True)
    p.add_argument('--commit',required=True)
    a=p.parse_args();b=json.loads(a.baseline.read_text())
    result=retention(load_rows(a.manifest,b,a.directory,a.commit),b)
    a.output.write_text(json.dumps(result,indent=2)+'\n');print(json.dumps(result,indent=2))
if __name__=='__main__':main()
