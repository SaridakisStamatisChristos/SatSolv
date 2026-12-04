#!/usr/bin/env python3
"""Fail-closed synthetic checks for fixed-work matching; not solver evidence."""
import copy
from v41_recovery_gate import arms,trajectory,CAP,HOT,TICK,RED,V22,KISSAT
a=arms(['base'],'test',fixed=True)
assert [x['name'] for x in a]==['control','plain','candidate']
assert a[0]['source_commit']==V22 and a[1]['flags']==['base','--walk-budget','0']
assert a[2]['flags']==['base','--walk-budget','0',HOT]
b=arms(['base'],'test')
assert len(b)==7 and b[-1]['source_commit']==KISSAT and b[-2]['flags']==['base',HOT,TICK,RED]
rec={'timed_out':False,'crashed':False,'result':'UNKNOWN','proof_sha256':'a'*64,'stdout':'s UNKNOWN',
     'stats':{'conflicts':CAP,'decisions':200001,'propagations':300001,'restarts':42,
              'learnt_clauses':CAP,'deleted_learnt_clauses':100,'proof_bytes':1000}}
base=trajectory(rec);assert base is not None
for field,value in [('timed_out',True),('crashed',True),('result','ERROR'),('stats',None)]:
    q=copy.deepcopy(rec);q[field]=value;assert trajectory(q) is None
q=copy.deepcopy(rec);q['stats']['conflicts']=CAP-1;assert trajectory(q) is None
q=copy.deepcopy(rec);q['proof_sha256']='b'*64;assert trajectory(q)!=base
q=copy.deepcopy(rec);q['stats']['propagations']+=1;assert trajectory(q)!=base
q=copy.deepcopy(rec);q['result']='SAT';q['stdout']='s SATISFIABLE\nv 1 -2 0';assert trajectory(q)!=base
print('PASS v41 gate controls: exact-work boundary, proof/counter identity, incomplete evidence rejection')
