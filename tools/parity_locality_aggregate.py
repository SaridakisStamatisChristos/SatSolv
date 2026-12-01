#!/usr/bin/env python3
"""Strict frozen-corpus sharded parity adoption gate."""
import argparse,json,math,hashlib
from pathlib import Path
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--manifest',type=Path,required=True);p.add_argument('--directory',type=Path,required=True)
    p.add_argument('--commit',required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    assert hashlib.sha256(a.manifest.read_bytes()).hexdigest()=='7ef151bdfce7cd0344e27643446f2509823b43432a64292661a6de86ceb26a53'
    expected=json.loads(a.manifest.read_text())['instances'];rows={}
    common=['--experimental-target-phases','--search-warmup','1000000','--experimental-fast-core','--experimental-literal-cache']
    names=['control','candidate','kissat']
    for i in range(6):
        d=json.loads((a.directory/f'parity-result-{i}.json').read_text())
        assert d['certification']['passed'] and d['pins']['harness_commit']==a.commit
        env=d['environment']
        assert env['solver_seconds']==60 and env['proof_seconds']==300 and env['memory_gib']==4 and env['seed']==1
        arms=d['pins']['config']['arms']
        assert [x['name'] for x in arms]==names
        assert all(x['source_commit']==a.commit for x in arms[:2])
        assert len({x['binary_sha256'] for x in arms[:2]})==1
        assert [x['flags'] for x in arms]==[common,common+['--experimental-parity-locality'],[]]
        assert arms[2]['source_commit']=='8af8e56f174b778aef3aa45af9f739b2a5f492c2'
        assert [r['instance'] for r in d['rows']]==[x['name'] for x in expected[i::6]]
        for r,case in zip(d['rows'],expected[i::6]):
            assert r['sha256']==case['sha256'] and r['expected']==case['expected']
            assert r['instance'] not in rows and set(r['solvers'])==set(names)
            for x in r['solvers'].values():
                assert math.isfinite(x['elapsed']) and x['elapsed']>=0 and not x['crashed']
                if x['result'] in ('SAT','UNSAT'):assert x['verified'] and x['result']==case['expected']
            rows[r['instance']]=r['solvers']
    assert len(rows)==len(expected)==30
    def eligible(x):return x['verified'] and not x['timed_out'] and x['elapsed']<=60
    summary={n:{'solved':sum(eligible(r[n]) for r in rows.values()),'par2':sum(r[n]['elapsed'] if eligible(r[n]) else 120 for r in rows.values())/30} for n in names}
    gains=[k for k,r in rows.items() if eligible(r['candidate']) and not eligible(r['control'])]
    losses=[k for k,r in rows.items() if eligible(r['control']) and not eligible(r['candidate'])]
    gate=not losses and bool(gains) and summary['candidate']['solved']>=11 and summary['candidate']['par2']<=summary['control']['par2']
    result={'summary':summary,'gains':gains,'losses':losses,'adoption_gate':gate,'strict_kissat_superiority':summary['candidate']['solved']>summary['kissat']['solved'] and summary['candidate']['par2']<summary['kissat']['par2'],'general_sota_established':False}
    a.output.write_text(json.dumps(result,indent=2)+'\n');print(json.dumps(result,indent=2))
if __name__=='__main__':main()
