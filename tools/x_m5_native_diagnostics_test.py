#!/usr/bin/env python3
"""Preflight M5 exact configuration matrix and native verifier paths."""
import argparse,tempfile
from pathlib import Path
from x_m5_native_diagnostics import validate_spec,plans,ROWS,SMALL,LARGE,compact_stats
from x2026_hybrid_m4 import observation,SEC,CAP
from x_m4_policy import valid_record

def main():
    p=argparse.ArgumentParser()
    for k in ('binary','drat-trim','lrat-check'):p.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    a=p.parse_args()
    validate_spec()
    assert len(SMALL)==6 and len(LARGE)==2
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for truth,data in [('sat','p cnf 2 2\n1 2 0\n-1 2 0\n'),('unsat','p cnf 1 2\n1 0\n-1 0\n')]:
            cnf=root/(truth+'.cnf');cnf.write_text(data)
            for plan in plans(ROWS[0]):
                with tempfile.TemporaryDirectory(dir=root) as w:
                    r=observation(a,plan['lane'],{},root,{'expected':truth},cnf,Path(w),native_flags=plan['flags'],internal_seconds=plan['seconds'])
                    assert r['result'].lower()==truth and valid_record(r,SEC,CAP,300,truth), (plan,r)
                    assert r['peak_rss_kib']>0 and r['rss_samples']>0
                    if '--profile-core' in plan['flags']:assert 'profile_ns' in compact_stats(r)
    print('PASS M5 exact flags, SAT/UNSAT certification, and telemetry',flush=True)
if __name__=='__main__':main()
