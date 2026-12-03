#!/usr/bin/env python3
"""Falsify the repeatability aggregator: never qualify a union of solves."""
import copy,json
from pathlib import Path
from repeatability_audit import summarize

def rec(solved,elapsed=1):
    return {'result':'SAT' if solved else 'TIMEOUT','verified':solved,
            'timed_out':not solved,'elapsed':elapsed,'verification':{}}

b=json.loads(Path('evidence/core-v19-baseline.json').read_text())
rows={n:{'candidate':rec(True),'kissat':rec(False,60)} for n in b['solved_instances']}
for i in range(14):rows['extra'+str(i)]={'candidate':rec(False,60),'kissat':rec(False,60)}
stable=summarize([copy.deepcopy(rows) for _ in range(3)],b)
assert stable['repeatability_gate'] and len(stable['stable_candidate_solves'])==16
assert not stable['successor_qualified'] and not stable['general_sota_established']
bad=copy.deepcopy(rows);lost=b['solved_instances'][0]
bad[lost]['candidate']=rec(False,60);bad['extra0']['candidate']=rec(True)
unstable=summarize([rows,bad,rows],b)
assert not unstable['repeatability_gate'] and unstable['unreproduced_baseline']==[lost]
assert unstable['per_case'][lost]['candidate']['solved_repeats']==2
assert unstable['per_case']['extra0']['candidate']['solved_repeats']==1
for incomplete in ([rows,rows],[rows,rows,dict(list(rows.items())[:-1])]):
    try:summarize(incomplete,b)
    except ValueError:pass
    else:raise AssertionError('missing repeat/instance accepted')
for field,value in [('verified',False),('elapsed',60.01),('result','UNKNOWN')]:
    broken=copy.deepcopy(rows);broken[lost]['candidate'][field]=value
    assert not summarize([rows,rows,broken],b)['repeatability_gate'],field
print('PASS: repeat audit rejects union substitution, missing repetitions, unverified/over-budget solves')
