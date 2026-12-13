#!/usr/bin/env python3
"""Diagnostic tests: real process launch, group timeout, RSS and checker verdict."""
import sys,tempfile
from pathlib import Path
from x2026_hybrid_m4 import execute,drat_verified,NAMES,SPEC,pinned_rows

def main():
    assert len(NAMES)==9 and len(set(NAMES))==9
    assert SPEC['solver_seconds']==60 and SPEC['checker_seconds']==300
    assert SPEC['memory_gib_per_process']==4 and SPEC['output_file_cap_bytes']==2*1024**3
    rows,_=pinned_rows()
    assert len(rows)==8 and all(r['split'] in ('train','validation') for r in rows)
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);out=root/'out';err=root/'err'
        r=execute([sys.executable,'-c','print("s SATISFIABLE")'],root,5,out,err)
        assert r['exit_code']==0 and not r['timed_out'] and r['peak_rss_kib']>0,r
        r=execute([sys.executable,'-c','import time; print("s UNSATISFIABLE",flush=True); time.sleep(5)'],root,.2,out,err)
        assert r['timed_out'] and r['exit_code']<0 and b's UNSATISFIABLE' in out.read_bytes(),r
    assert drat_verified('s VERIFIED\n',0)
    assert drat_verified('c trivial UNSAT\ns VERIFIED\n',1)
    assert not drat_verified('s VERIFIED\n',-9)
    assert not drat_verified('s VERIFIED\ns NOT VERIFIED\n',0)
    assert not drat_verified('s VERIFIED\n',1)
    print('PASS M4 runner preflight')
if __name__=='__main__':main()
