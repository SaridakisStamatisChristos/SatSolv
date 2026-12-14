#!/usr/bin/env python3
"""Exercise actual relative CNF path against separate working directory."""
import argparse, tempfile
from pathlib import Path
from x_m5_integrated import paired
from x_m4_policy import valid_record

def main():
    p=argparse.ArgumentParser()
    for k in ('binary','drat-trim','lrat-check'):p.add_argument('--'+k,type=lambda x:Path(x).resolve(),required=True)
    a=p.parse_args()
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as cache, tempfile.TemporaryDirectory() as work:
        for i,(truth,data) in enumerate([('sat','p cnf 1 1\n1 0\n'),('unsat','p cnf 1 2\n1 0\n-1 0\n')]):
            cnf=Path(cache)/'test.cnf';cnf.write_text(data)
            row=paired(a,{'name':'relative-path-regression','expected':truth},cnf.relative_to(Path.cwd()),1,i,Path(work))
            for n,r in row['records'].items():
                assert r['result'].lower()==truth and valid_record(r,60,2**31,300,truth),(n,r)
                assert Path(r['command'][1]).is_absolute(),r
    print('PASS relative CNF path regression: both arms, SAT and UNSAT')
if __name__=='__main__':main()
