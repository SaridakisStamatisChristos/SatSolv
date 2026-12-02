#!/usr/bin/env python3
"""Falsify the retention gate: replacements, wrong results and timing."""
import copy,json
from pathlib import Path
from current_v19_gate import retention,eligible

def rec(solved=True,elapsed=1):
    return {'result':'SAT' if solved else 'TIMEOUT','verified':solved,'timed_out':not solved,'elapsed':elapsed,'verification':{}}

b=json.loads(Path('evidence/core-v19-baseline.json').read_text())
rows={n:{'candidate':rec(),'kissat':rec(False,60)} for n in b['solved_instances']}
for i in range(14):rows['extra'+str(i)]={'candidate':rec(False,60),'kissat':rec(False,60)}
assert retention(rows,b)['retention_gate']
assert not retention(rows,b)['successor_gate']
new=copy.deepcopy(rows);new['extra0']['candidate']=rec()
assert retention(new,b)['successor_gate']
for field,value in [('verified',False),('timed_out',True),('elapsed',60.01),('result','UNKNOWN')]:
    bad=copy.deepcopy(rows);bad[b['solved_instances'][0]]['candidate'][field]=value
    bad['extra0']['candidate']=rec()
    assert not retention(bad,b)['retention_gate'],field
assert not eligible(rec(False,0))
assert retention(rows,b)['summary']['candidate']['par2']==(16+14*120)/30
print('PASS: retention gate rejects lost baseline solves even if replaced, unverified answers, timeouts and over-budget results')
