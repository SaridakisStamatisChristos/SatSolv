#!/usr/bin/env python3
"""Read immutable prior M5.3 summary; verify shared path failure from raw records."""
import json,sys
from pathlib import Path
d=json.loads(Path(sys.argv[1]).read_text())
assert d['commit']=='7a1a38504009ae552dcac16c573757abb1dceede'
assert d['pilot']['passed'] and not d['retention']['passed']
records=[r for doc in d['raw'] for row in doc['rows'] if 'resolved_sha256' in row for r in row['records'].values()]
assert len(records)==60
for r in records:
    assert r['result']=='ERROR' and not r['verified'] and r['issue']=='invalid solver status',r
    assert not Path(r['command'][1]).is_absolute(),r
    print(r['name'],r['exit_code'],r['command'][1],r.get('stderr_tail','').strip())
assert all('missing hybrid DIMACS header' in r.get('stderr_tail','') for r in records)
print('PASS: all 60 historical errors are missing-header failures on relative paths; pilot preserved')
