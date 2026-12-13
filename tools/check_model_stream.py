#!/usr/bin/env python3
"""Independent streaming DIMACS/model checker, bounded by the invoking runner."""
import sys
from pathlib import Path

def model_values(model,nvars):
    values=bytearray(nvars+1);status_count=0
    with model.open('rb') as f:
        for raw in f:
            s=raw.strip()
            if s.startswith(b's '):
                if s!=b's SATISFIABLE':raise ValueError('invalid model status')
                status_count+=1
            elif s.startswith(b'v '):
                for token in s[2:].split():
                    lit=int(token)
                    if not lit:continue
                    v=abs(lit)
                    if v>nvars:raise ValueError('model out of range')
                    val=1 if lit>0 else 2
                    if values[v] not in (0,val):raise ValueError('contradictory model')
                    values[v]=val
    if status_count!=1:raise ValueError('missing or duplicate model status')
    return values

def check(cnf,model):
    values=None;nvars=nclauses=None;count=0;satisfied=False;pending=False
    # A single forward iteration consumes the header exactly once. No rewind
    # or second iterator; no assumption about clause boundaries at newlines.
    with cnf.open('rb') as f:
        for raw in f:
            s=raw.strip()
            if not s or s.startswith(b'c'):continue
            if s.startswith(b'p'):
                if values is not None:raise ValueError('duplicate header')
                p=s.split()
                if len(p)!=4 or p[:2]!=[b'p',b'cnf']:raise ValueError('invalid header')
                nvars,nclauses=map(int,p[2:])
                if nvars<0 or nclauses<0:raise ValueError('negative header')
                values=model_values(model,nvars)
                continue
            if values is None:raise ValueError('missing header')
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
    if values is None:raise ValueError('missing header')
    if pending or count!=nclauses:raise ValueError('clause count or terminator mismatch')
    return True
if __name__=='__main__':
    try:check(Path(sys.argv[1]),Path(sys.argv[2]));print('PASS: model satisfies every original clause')
    except Exception as e:print('FAIL:',e,file=sys.stderr);sys.exit(1)
