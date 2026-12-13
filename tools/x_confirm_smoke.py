#!/usr/bin/env python3
"""Exercise the actual mixed harness with the exact confirmation arm contract."""
import argparse,json,subprocess,sys,tempfile
from pathlib import Path
from x_confirm import arms,sha,write

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','kissat','drat-trim','lrat-check'):p.add_argument('--'+flag,type=Path,required=True)
    p.add_argument('--commit',required=True)
    a=p.parse_args()
    root=Path.cwd()
    flags=json.loads((root/'evidence/core-x-baseline.json').read_text())['flags']
    manifest=json.loads((root/'benchmarks/smoke_manifest.json').read_text())
    for item in manifest['instances']:item['sha256']=sha(root/item['path'])
    with tempfile.TemporaryDirectory() as td:
        td=Path(td);mf=td/'manifest.json';cf=td/'config.json';out=td/'result.json'
        write(mf,manifest)
        write(cf,{'manifest_sha256':sha(mf),'instance_count':len(manifest['instances']),'arms':arms(flags,a.commit,str(a.binary.resolve()),str(a.kissat.resolve()))})
        subprocess.run([sys.executable,'tools/mixed_campaign.py','--manifest',str(mf),'--config',str(cf),'--root',str(root),'--drat-trim',str(a.drat_trim),'--lrat-check',str(a.lrat_check),'--time-limit','5','--verification-time-limit','30','--memory-gib','4','--minimum-solves','0','--output',str(out)],check=True)
        d=json.loads(out.read_text());assert d['certification']['passed'] and len(d['rows'])==5
        assert set(d['summary'])=={'candidate','control','kissat'}
        assert all(m['solved']==5 for m in d['summary'].values())
        for row in d['rows']:
            assert row['solvers']['control']['stats']['x_feedback']==0
        print('PASS actual confirmation harness: 15 verified outcomes')
if __name__=='__main__':main()
