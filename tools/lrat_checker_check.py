#!/usr/bin/env python3
"""Independent verifier regression: original CNF, wide clause and negative proof."""
import argparse,subprocess,tempfile
from pathlib import Path
from check_rup import parse_cnf,rup
def main():
    p=argparse.ArgumentParser();p.add_argument("checker",type=lambda s:Path(s).resolve());a=p.parse_args()
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/"input.cnf";proof=root/"proof.lrat"
        cases=[
            ("small-60","p cnf 1 3\n-1 0\n1 0\n1 1 1 -1 0\n","4 0 1 2 0\n",True),
            ("wide clause","p cnf 1 3\n-1 0\n1 0\n"+"1 "*4096+"-1 0\n","4 0 1 2 0\n",True),
            ("false empty lemma","p cnf 1 1\n1 0\n","2 0 1 0\n",False),
            ("empty original","p cnf 0 1\n0\n","2 0 1 0\n",True),
        ]
        for label,formula,certificate,expected in cases:
            cnf.write_text(formula);proof.write_text(certificate)
            assert rup(parse_cnf(cnf),())==expected,label
            r=subprocess.run([str(a.checker),str(cnf),str(proof)],capture_output=True,text=True,timeout=30)
            passed=r.returncode==0 and "c VERIFIED" in r.stdout.splitlines()
            assert r.returncode>=0 and passed==expected,(label,r)
            if not expected:assert r.returncode!=0 and "c NOT VERIFIED" in r.stdout.splitlines(),(label,r)
            print("PASS",label,flush=True)
if __name__=="__main__":main()
