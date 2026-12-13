#!/usr/bin/env python3
"""Diagnostic-only conflict-stop patch; never build a competitive binary from it."""
import argparse,hashlib,json,subprocess
from pathlib import Path
CAP=100000
ANCHOR='            while (true) {\n                if (timed_out()) {'
INSERT=f'''            while (true) {{
                // Diagnostic fixed-conflict boundary: never claim UNSAT.
                if (stats_.conflicts >= {CAP}ULL) {{
                    output.result = SolveResult::Unknown;
                    break;
                }}
                if (timed_out()) {{'''
def sha(s):return hashlib.sha256(s).hexdigest()
def patch(root,commit):
    actual=subprocess.check_output(['git','-C',str(root),'rev-parse','HEAD'],text=True).strip()
    if actual!=commit:raise ValueError('source pin')
    source=root/'src/solver_v2.cpp'
    old=source.read_bytes()
    if subprocess.check_output(['git','-C',str(root),'diff','--','src/solver_v2.cpp']):raise ValueError('dirty diagnostic source')
    text=old.decode()
    if text.count(ANCHOR)!=1:raise ValueError('ambiguous fixed-work anchor')
    new=text.replace(ANCHOR,INSERT).encode()
    source.write_bytes(new)
    return {'source_commit':commit,'cap':CAP,'original_sha256':sha(old),'patched_sha256':sha(new),'insertion_sha256':sha(INSERT.encode())}
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root',type=Path,required=True);p.add_argument('--commit',required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    if a.output.exists():raise ValueError('refuse overwrite')
    a.output.write_text(json.dumps(patch(a.root,a.commit),indent=2)+'\n')
if __name__=='__main__':main()
