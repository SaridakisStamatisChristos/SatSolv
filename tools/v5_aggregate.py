#!/usr/bin/env python3
"""Combine six disjoint frozen-corpus shards without hiding regressions."""
import argparse,json,math
from pathlib import Path

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--manifest',type=Path,required=True)
    p.add_argument('--directory',type=Path,required=True)
    p.add_argument('--commit',required=True)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    expected=json.loads(a.manifest.read_text())['instances']
    rows={}
    flags=['--experimental-target-phases','--search-warmup','1000000']
    exact=['--experimental-fast-core','--experimental-literal-cache']
    names=['control','candidate','groups','kissat']
    for i in range(6):
        d=json.loads((a.directory/f'v5-result-{i}.json').read_text())
        assert d['certification']['passed']
        env=d['environment']
        assert env['solver_seconds']==60 and env['proof_seconds']==300 and env['memory_gib']==4 and env['seed']==1
        arms=d['pins']['config']['arms']
        assert [x['name'] for x in arms]==names
        assert all(x['source_commit']==a.commit for x in arms[:3])
        assert len({x['binary_sha256'] for x in arms[:3]})==1
        assert [x['flags'] for x in arms]==[flags,flags+exact,flags+exact+['--experimental-bva-groups','--bva-budget','20000000','--bva-max-variables','128'],[]]
        assert arms[3]['source_commit']=='8af8e56f174b778aef3aa45af9f739b2a5f492c2'
        assert [r['instance'] for r in d['rows']]==[x['name'] for x in expected[i::6]]
        for r,case in zip(d['rows'],expected[i::6]):
            assert r['sha256']==case['sha256'] and r['expected']==case['expected']
            assert r['instance'] not in rows and set(r['solvers'])==set(names)
            for x in r['solvers'].values():
                assert math.isfinite(x['elapsed']) and x['elapsed']>=0 and not x['crashed']
                if x['result'] in ('SAT','UNSAT'):
                    assert x['verified'] and x['result']==case['expected']
            rows[r['instance']]=r['solvers']
    assert len(rows)==len(expected)==30
    def eligible(x): return x['verified'] and not x['timed_out'] and x['elapsed']<=60
    summary={n:{'solved':sum(eligible(r[n]) for r in rows.values()),
                'par2':sum(r[n]['elapsed'] if eligible(r[n]) else 120 for r in rows.values())/30} for n in names}
    def compare(candidate,control):
        return {'gains':[k for k,r in rows.items() if eligible(r[candidate]) and not eligible(r[control])],
                'losses':[k for k,r in rows.items() if eligible(r[control]) and not eligible(r[candidate])]}
    exact_delta=compare('candidate','control')
    group_delta=compare('groups','candidate')
    exact_ok=not exact_delta['losses'] and summary['candidate']['solved']>=10 and summary['candidate']['par2']<=summary['control']['par2']
    group_ok=not group_delta['losses'] and bool(group_delta['gains']) and summary['groups']['par2']<=summary['candidate']['par2']
    result={'summary':summary,'exact_delta':exact_delta,'group_delta':group_delta,'exact_nonregression':exact_ok,
            'group_eligible_for_holdout':group_ok,'general_sota_established':False}
    a.output.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))
if __name__=='__main__': main()
