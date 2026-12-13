#!/usr/bin/env python3
"""Replay the exact four LRAT authorization failures before retention."""
import argparse,json,subprocess,sys
from pathlib import Path
from proof_formats import lrat_authorized
from x_hybrid_full import arms,subset
from v41_recovery_gate import sha,write,require

NAMES={'intervals7.cnf','or_randxor_k3_n520_m520.cnf','tseitin_d3_n10000.cnf','posixpath__joinrealpath_13.cnf'}
def main():
    p=argparse.ArgumentParser()
    for k in ('manifest','baseline','x-baseline','binary','drat-trim','lrat-check','output'):p.add_argument('--'+k,type=Path,required=True)
    p.add_argument('--commit',required=True);a=p.parse_args()
    hybrid=['--experimental-x-hybrid'];explicit=['--experimental-parity-lrat']
    assert lrat_authorized(explicit,{}) and not lrat_authorized([],{})
    assert lrat_authorized(hybrid,{'hybrid_route':1,'compact_path':0})
    for s in ({},{'hybrid_route':2,'compact_path':1},{'hybrid_route':1,'compact_path':1},{'hybrid_route':1},{'hybrid_route':0,'compact_path':0}):
        assert not lrat_authorized(hybrid,s)
    assert not lrat_authorized(['--experimental-x-compact'],{'hybrid_route':1,'compact_path':0})
    items,_,flags=subset(a);rows=[r for r in items if r['name'] in NAMES]
    require(len(rows)==4 and {r['name'] for r in rows}==NAMES,'exact regression set')
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    m=out/'manifest.json';c=out/'config.json'
    m.write_text(json.dumps({'count':len(rows),'instances':rows}))
    write(c,{'manifest_sha256':sha(m),'instance_count':len(rows),'arms':arms(flags,a.commit,str(a.binary.resolve()))})
    tools=Path(__file__).resolve().parent
    subprocess.run([sys.executable,str(tools/'fetch_benchmarks.py'),'--manifest',str(m),'--dest',str(out/'cache')],check=True)
    result=out/'results.json'
    subprocess.run([sys.executable,str(tools/'mixed_campaign.py'),'--manifest',str(m),'--config',str(c),'--root',str(out/'cache'),'--drat-trim',str(a.drat_trim.resolve()),'--lrat-check',str(a.lrat_check.resolve()),'--time-limit','60','--verification-time-limit','300','--memory-gib','4','--minimum-solves','0','--output',str(result)],check=True)
    d=json.loads(result.read_text())
    require(d['certification']['passed'] and len(d['rows'])==4,'regression coverage')
    for row in d['rows']:
        for name,r in row['solvers'].items():
            require(r['result']=='UNSAT' and r['verified'] and r['verification']['proof_format']=='lrat','actual independent LRAT verification '+row['instance']+' '+name)
    print('PASS all four LRAT counterexamples, both arms independently verified')
if __name__=='__main__':main()
