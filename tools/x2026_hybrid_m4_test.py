#!/usr/bin/env python3
"""Diagnostic tests: real process launch, group timeout, RSS and checker verdict."""
import sys,tempfile,signal
from types import SimpleNamespace
from unittest.mock import patch
import x2026_hybrid_m4 as m4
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
    # Real subprocesses reproduce the race with a native-style stats file.
    # No benchmark identity or candidate-specific exception is involved.
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'input.cnf';cnf.write_text('p cnf 1 1\n1 0\n')
        cases=[
            ('empty', '', '', True, 'TIMEOUT', 'invalid'),
            ('partial','{"result":','',True,'TIMEOUT','invalid'),
            ('missing',None,'',True,'TIMEOUT','missing'),
            ('complete','{"result":"UNKNOWN","proof_bytes":0}','',True,'TIMEOUT','complete'),
            ('finished_bad','{','s UNKNOWN',False,'ERROR','invalid'),
            ('crashed_partial','{','',False,'ERROR','invalid'),
            ('finished_missing',None,'s UNKNOWN',False,'ERROR','missing'),
            ('definitive_bad','{','s SATISFIABLE',True,'ERROR','invalid'),
            ('garbage_status','{','s GARBAGE',True,'ERROR','invalid'),
            ('finished_good','{"result":"UNKNOWN","proof_bytes":0}','s UNKNOWN',False,'UNKNOWN','complete'),
        ]
        for name,payload,status,sleep,expected,state in cases:
            work=root/name;work.mkdir()
            fake=work/'solver';fake.write_text('#!'+sys.executable+'\nimport sys,time\nfrom pathlib import Path\n'+
                ('Path(sys.argv[sys.argv.index("--stats-json")+1]).write_text('+repr(payload)+')\n' if payload is not None else '')+
                ('print('+repr(status)+',flush=True)\n' if status else '')+
                ('time.sleep(5)\n' if sleep else 'sys.exit(3)\n' if name=='crashed_partial' else ''))
            fake.chmod(0o700)
            with patch.object(m4,'SEC',.3):
                r=m4.observation(SimpleNamespace(binary=fake),'hybrid',{},root,{'expected':'sat'},cnf,work)
            assert r['result']==expected and r['telemetry_state']==state and not r['verified'] and not r['eligible'],(name,r)
            if expected=='TIMEOUT':
                assert r['timed_out'] and r['exit_code']==-signal.SIGKILL and not r['issue'],r
            if payload is not None:assert r['telemetry_bytes']==len(payload) and len(r['telemetry_sha256'])==64,r
            if expected=='ERROR':assert r['issue_kind'],r
    print('PASS 10 real-process deadline/telemetry classification regressions')
    assert drat_verified('s VERIFIED\n',0)
    assert drat_verified('c trivial UNSAT\ns VERIFIED\n',1)
    assert not drat_verified('s VERIFIED\n',-9)
    assert not drat_verified('s VERIFIED\ns NOT VERIFIED\n',0)
    assert not drat_verified('s VERIFIED\n',1)
    print('PASS M4 runner preflight')
if __name__=='__main__':main()
