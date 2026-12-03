#!/usr/bin/env python3
import copy,json
from pathlib import Path
from v25_paired_gate import summarize,NAMES
b=json.loads(Path('evidence/core-v19-baseline.json').read_text())
def rec(ok):return {'result':'SAT' if ok else 'TIMEOUT','verified':ok,'timed_out':not ok,'elapsed':1 if ok else 60,'verification':{}}
rows={n:{a:rec(a!='kissat') for a in NAMES} for n in b['solved_instances']}
for i in range(14):rows['extra'+str(i)]={a:rec(a=='candidate' and i==0) for a in NAMES}
assert summarize([rows,rows,rows],b)['promotion_gate']
bad=copy.deepcopy(rows);lost=b['solved_instances'][0];bad[lost]['candidate']=rec(False);bad['extra1']['candidate']=rec(True)
assert not summarize([rows,bad,rows],b)['promotion_gate']
bad=copy.deepcopy(rows);bad['extra1']['control']=rec(True)
assert not summarize([rows,bad,rows],b)['promotion_gate']
bad=copy.deepcopy(rows);bad[lost]['candidate']['stats']={'walk_attempts':1,'walk_trigger_conflicts':500000,'walk_phase_hash':1}
other=copy.deepcopy(bad);other[lost]['candidate']['stats']['walk_phase_hash']=2
assert not summarize([bad,other,bad],b)['promotion_gate']
try:summarize([rows,rows],b)
except ValueError:pass
else:raise AssertionError('missing repeat accepted')
print('PASS: strict paired gate, historical retention, no union, phase mismatch and repeat coverage')
