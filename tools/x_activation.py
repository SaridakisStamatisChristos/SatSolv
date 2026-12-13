#!/usr/bin/env python3
"""Exercise real search transitions and feedback, not just flag permutations."""
import argparse,json,re,tempfile
from pathlib import Path
import benchmark

KEYS=('conflicts','decisions','propagations','restarts','walk_attempts','walk_work','x_feedback','x_mode_switches','x_probe_backoffs','proof_bytes')
EVENTS={'enter','conflict','walk-enter','walk-exit'}

def checkpoints(stderr):
    rows=[]
    # Ignore a truncated final line after SIGKILL. Reject malformed complete
    # diagnostic records; unrelated stderr stays in the raw transcript.
    for line in stderr.splitlines(keepends=True):
        if not line.startswith('X_PROGRESS '):continue
        if not line.endswith('\n'):continue
        parts=line.split()
        if len(parts)!=12 or parts[1] not in EVENTS or any(not re.fullmatch(r'[0-9]+',v) for v in parts[2:]):
            raise ValueError('malformed progress: '+line)
        row=dict(zip(KEYS,map(int,parts[2:])))
        if rows and any(row[k]<rows[-1][k] for k in KEYS):raise ValueError('counter regression')
        row['event']=parts[1];rows.append(row)
    if rows and (rows[0]['event']!='enter' or rows[0]['conflicts']!=0):raise ValueError('missing entry')
    return rows

def pigeon(p):
    h=p-1;v=lambda i,j:1+i*h+j
    rows=[[v(i,j) for j in range(h)] for i in range(p)]
    rows.extend([-v(i,j),-v(k,j)] for j in range(h) for i in range(p) for k in range(i+1,p))
    return p*h,rows

def feedback_fixture():
    # Inconsistent core needs a CDCL refutation. Independent negative-phase
    # pairs give the walker a large improving-but-never-satisfying trajectory.
    rows=[[1,2],[1,-2],[-1,2],[-1,-2]]
    for v in range(3,35,2):rows.extend([[-v,-v-1],[-v,v+1]])
    return 34,rows

def main():
    p=argparse.ArgumentParser()
    for flag in ('binary','drat-trim','output'):p.add_argument('--'+flag,type=Path,required=True)
    a=p.parse_args();rows=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td);cnf=root/'original.cnf';proof=root/'proof';stats=root/'stats.json'
        common=['--no-congruence','--experimental-fast-core','--experimental-literal-cache','--experimental-specialized-hotpath']
        def execute(name,n,cs,flags,deadline=60,timeout_ok=False):
            cnf.write_text(f'p cnf {n} {len(cs)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in cs))
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            r=benchmark.run_cmd([str(a.binary.resolve()),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*common,*flags],deadline,4*1024**3)
            progress=checkpoints(r['stderr'])
            if r['timed_out'] and timeout_ok:
                assert progress and not r['crashed']
                rows.append(dict(name=name,result='TIMEOUT',verified=False,progress=progress,raw=r))
                return None,None
            assert not r['timed_out'] and not r['crashed'] and r['exit_code']==20,r
            s=json.loads(stats.read_text());assert s['proof_bytes']==proof.stat().st_size
            ok,verification=benchmark.verify_unsat(a.drat_trim.resolve(),cnf,proof,300)
            assert ok,verification
            if progress:assert all(s[k]>=progress[-1][k] for k in KEYS)
            rows.append(dict(name=name,result='UNSAT',verified=True,stats=s,progress=progress,verification=verification))
            return s,(r['stdout'],proof.read_bytes(),tuple(s[k] for k in KEYS))
        progress='--experimental-x-progress'
        n,cs=pigeon(9)
        common_flags=['--experimental-x-restarts','--experimental-x-branch','--experimental-target-phases','--experimental-x-inprocess','--experimental-split-probe','--split-probe-start','1','--split-probe-budget','1','--experimental-x-retention']
        s,trajectory=execute('pressure',n,cs,common_flags)
        t,other=execute('pressure-progress',n,cs,common_flags+[progress])
        assert trajectory==other,'diagnostic altered fixed-work proof or trajectory'
        assert s['x_mode_switches']>0 and s['x_stable_conflicts']>0 and s['x_probe_backoffs']>0 and s['x_utility_reductions']>0,s
        n,cs=feedback_fixture()
        s,_=execute('feedback',n,cs,['--experimental-x-cooperate','--walk-start-conflicts','0','--walk-budget','80000',progress])
        assert s['x_feedback']>0 and s['x_feedback_variables']>0 and s['walk_found']==0 and s['walk_best_unsat']<=s['walk_initial_unsat']//2,s
        n,cs=pigeon(12)
        _,_=execute('external-deadline',n,cs,[progress],deadline=0.5,timeout_ok=True)
        assert rows[-1]['result']=='TIMEOUT','deadline fixture did not time out'
        assert rows[-1]['progress'][0]['event']=='enter'
        print('PASS activation:',{r['name']:{k:r.get('stats',{}).get(k) for k in ('x_mode_switches','x_stable_conflicts','x_feedback','x_feedback_variables','x_probe_backoffs','x_utility_reductions')} for r in rows})
    a.output.write_text(json.dumps({'status':'PASS','rows':rows},indent=2)+'\n')

if __name__=='__main__':main()
