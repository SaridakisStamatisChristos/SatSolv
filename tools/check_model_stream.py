#!/usr/bin/env python3
"""Independent streaming DIMACS/model checker, bounded by the invoking runner."""
import sys
from pathlib import Path

def check(cnf,model):
    with cnf.open('rb') as f:
        nvars=nclauses=None
        for line in f:
            s=line.strip()
            if not s or s.startswith(b'c'):continue
            p=s.split()
            if len(p)!=4 or p[:2]!=[b'p',b'cnf']:raise ValueError('invalid header')
            nvars,nclauses=map(int,p)
            if nvars<0 or nclauses<0:raise ValueError('negative header')
            break
        if nvars is None:raise ValueError('missing header')
        values=bytearray(nvars+1);statuses=[]
        with model.open('rb') as m:
            for line in m:
                s=line.strip()
                if s.startswith(b's '):statuses.append(s)
                elif s.startswith(b'v '):
                    for token in s[2:].split():
                        lit=int(token)
                        if not lit:continue
                        v=abs(lit)
                        if v>nvars:raise ValueError('model out of range')
                        val=1 if lit>0 else 2
                        if values[v] not in (0,val):raise ValueError('contradictory model')
                        values[v]=val
        if statuses!=[b's SATISFIABLE']:raise ValueError('invalid model status')
        count=0;satisfied=False;pending=False
        for line in f:
            s=line.strip()
            if not s or s.startswith(b'c'):continue
            for token in s.split():
                lit=int(token)
                if lit==0:
                    count+=1
                    if not satisfied:raise ValueError('unsatisfied clause '+str(count))
                    satisfied=False;pending=False
                else:
                    v=abs(lit)
                    if v>nvars:raise ValueError('literal out of range')
                    pending=True
                    satisfied=satisfied or values[v]==(1 if lit>0 else 2)
        if pending or count!=nclauses:raise ValueError('clause count or terminator mismatch')
    return True
if __name__=='__main__':
    try:check(Path(sys.argv[1]),Path(sys.argv[2]));print('PASS: model satisfies every original clause')
    except Exception as e:print('FAIL:',e,file=sys.stderr);sys.exit(1)
