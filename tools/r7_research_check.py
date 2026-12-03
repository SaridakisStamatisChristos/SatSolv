#!/usr/bin/env python3
"""Independent synthetic checks for research control logic; no performance claim."""
import copy
import tempfile
from pathlib import Path
from r7_research import (FEATURES, KISSAT, MAX_MASK, ablation_masks, evolve, flags,
                         identities, rank, screen_valid, select_holdout, sha, write)


def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError('invalid evidence accepted')


def measured(masks, generation):
    return {m: {'solved': 15 + (m % 5), 'losses': ['lost'] if m % 7 == 0 else [],
                'gains': [], 'par2': 60 + (m % 11)} for m in masks}


def rec(i, family, truth):
    return {'name': f'case{i}', 'path': f'cnf/{i}.cnf', 'sha256': f'{i:064x}',
            'gbd_hash': f'{i:032x}', 'isohash2': f'{i:016x}', 'family': family, 'expected': truth}


assert len(set(ablation_masks())) == 10
assert flags(MAX_MASK, []) == list(FEATURES)
assert flags(0, ['control']) == ['control']
for m in (-1, MAX_MASK+1, True, 1.5):
    rejected(lambda: flags(m, []))
first = evolve(measured); second = evolve(measured)
assert first == second and len(first['archive']) == 24
assert len({m for g in first['history'] for m in g['measured']}) == 24
assert first['winner_mask'] == min(map(int, first['archive']), key=lambda m: rank(m, first['archive'][str(m)]))
assert not first['promotion_authorized'] and first['training_only']
rejected(lambda: evolve(lambda masks, generation: {}))
rejected(lambda: evolve(measured, 1))
rejected(lambda: evolve(lambda masks, generation: {m: {'solved': 1, 'par2': float('nan'), 'losses': []} for m in masks}))

catalog = [rec(i, 'sat' if i <= 5 else 'unsat', 'SAT' if i <= 5 else 'UNSAT') for i in range(1,11)]
spec = {'per_family': 2, 'public_margin_seconds': 20, 'public_solver': 'ref',
        'families': [{'name': 'sat', 'expected': 'SAT'}, {'name': 'unsat', 'expected': 'UNSAT'}]}
public = [{'gbd_hash': r['gbd_hash'], 'solver': 'ref', 'result': r['expected'], 'seconds': '5'} for r in catalog]
public[1]['seconds'] = '40'
selected = select_holdout(catalog, public, spec, identities([catalog[0]]))
assert [r['name'] for r in selected] == ['case3','case4','case6','case7']
assert selected == select_holdout(list(reversed(catalog)), list(reversed(public)), spec, identities([catalog[0]]))
rejected(lambda: select_holdout(catalog, public+public[:1], spec, set()))
rejected(lambda: select_holdout(catalog, public, dict(spec, per_family=6), set()))
rejected(lambda: select_holdout(catalog, public, dict(spec, families=spec['families'][:1]), set()))
wrong = copy.deepcopy(public); wrong[0]['seconds'] = 'nan'
rejected(lambda: select_holdout(catalog, wrong, spec, set()))
unsafe = copy.deepcopy(catalog); unsafe[0]['path'] = '../escape.cnf'
rejected(lambda: select_holdout(unsafe, public, spec, set()))
iso = copy.deepcopy(catalog); iso[2]['isohash2'] = catalog[0]['isohash2']
assert select_holdout(iso, public, spec, identities([catalog[0]]))[0]['name'] == 'case4'

with tempfile.TemporaryDirectory() as td:
    manifest = Path(td)/'holdout.json'
    write(manifest, {'instances': selected, 'selection_spec_sha256': 'a'*64,
                     'public_results_sha256': 'b'*64, 'source_url': 'https://example.invalid/test-fixture'})
    report = {'manifest_sha256': sha(manifest), 'kissat_commit': KISSAT, 'kissat_sha256': 'c'*64,
              'drat_trim_sha256': 'd'*64, 'solver_seconds': 30, 'proof_seconds': 300, 'memory_gib': 4, 'seed': 1,
              'rows': [{'name': r['name'], 'sha256': r['sha256'], 'result': r['expected'], 'verified': True,
                        'elapsed': 5, 'timed_out': False, 'crashed': False, 'exit_code': 10 if r['expected']=='SAT' else 20} for r in selected]}
    assert screen_valid(report, manifest, 'c'*64, 'd'*64)
    rejected(lambda: screen_valid(report, manifest, 'c'*64, 'e'*64))
    for key, value in [('verified',False), ('elapsed',30.001), ('exit_code',0), ('timed_out',True), ('sha256','0'*64)]:
        bad = copy.deepcopy(report); bad['rows'][0][key] = value
        rejected(lambda: screen_valid(bad, manifest, 'c'*64, 'd'*64))
    rejected(lambda: screen_valid(dict(report, rows=report['rows'][:-1]), manifest, 'c'*64, 'd'*64))
print('PASS R7 research control: 24 deterministic genomes, all 8 feature ablations, blind holdout quotas, identity exclusions, screen provenance and fail-closed negatives')
