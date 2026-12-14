#!/usr/bin/env python3
"""Adversarial M5.2 route, shared-control and candidate selection tests."""
import argparse,tempfile
from pathlib import Path
from x_m5_full_budget import plans,validate_spec,route,pair_metrics,SEC,CAP
from x2026_hybrid_m4 import observation
from x_m4_policy import valid_record

def sat(t=5,rss=100):
    return dict(result='SAT',elapsed=t,proof_bytes=0,eligible=True,verified=True,timed_out=False,exit_code=10,
                peak_rss_kib=rss,verification=dict(verified=True,elapsed=1,timed_out=False))
def timeout():
    return dict(result='TIMEOUT',elapsed=60.01,proof_bytes=12,eligible=False,verified=False,timed_out=True,exit_code=-9)
def main():
    p=argparse.ArgumentParser()
    for k in ('binary','drat-trim','lrat-check'):p.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    a=p.parse_args();validate_spec()
    small={'variables':2,'clauses':2,'cnf_bytes':100}
    large={'variables':12582912,'clauses':0,'cnf_bytes':0}
    assert route(small)=='x' and route(large)=='compact'
    assert len(plans(small,1))==5 and len(plans(large,1))==1
    pair=dict(identity=dict(gbd_hash='a',expected='sat'),seed=1,route='x',
              records=dict(hybrid=sat(),control=sat(),retention=sat(2),deep=timeout(),combined=sat(4,1000000)))
    m=pair_metrics([pair]);assert m['retention']['screening_passed'] and not m['deep']['screening_passed'] and not m['combined']['screening_passed']
    compact=dict(identity=dict(gbd_hash='b',expected='sat'),seed=1,route='compact',records={'hybrid':sat(2)})
    m=pair_metrics([pair,compact]);assert m['retention']['solved']==2 and m['retention']['matched_x_solved_pairs']==1
    assert m['retention']['screening_passed'] and m['deep']['paired_losses']==[['a',1]]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for truth,data in [('sat','p cnf 2 2\n1 2 0\n-1 2 0\n'),('unsat','p cnf 1 2\n1 0\n-1 0\n')]:
            cnf=root/(truth+'.cnf');cnf.write_text(data)
            for plan in plans(small,2):
                with tempfile.TemporaryDirectory(dir=root) as w:
                    r=observation(a,plan['lane'],{},root,{'expected':truth},cnf,Path(w),native_flags=plan['flags'],seed=2)
                    assert r['result'].lower()==truth and valid_record(r,SEC,CAP,300,truth),(plan,r)
                    assert r['stats']['seed']==2 and r['stats']['profile_clock_switches']==0
    print('PASS M5.2 route, selection, seed and certificate preflight',flush=True)
if __name__=='__main__':main()
