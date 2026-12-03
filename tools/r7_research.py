#!/usr/bin/env python3
"""R7: bounded heuristic evolution, independent ablations, and blind holdout selection.

No network or CI dispatch. Use already built solvers/checkers and downloaded CNFs.
All training measurements are certified by mixed_campaign.py. Validation never
feeds the evolutionary search; it requires a separately frozen candidate.
"""
import argparse
import csv
import hashlib
import json
import math
import random
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FEATURES = ('--experimental-walk-cache', '--experimental-walk-feedback',
            '--experimental-walk-pairs', '--experimental-walk-progressive',
            '--experimental-walk-tick-trigger', '--experimental-clausal-sweep',
            '--experimental-learned-factor', '--experimental-coordinated-probe')
MAX_MASK = (1 << len(FEATURES)) - 1
HYBRID_MASK = MAX_MASK ^ (1 << 4)
V22 = '1b5fe321df884a8948bf0796f96dd946a70ca9f0'
KISSAT = '8af8e56f174b778aef3aa45af9f739b2a5f492c2'
DEV = '7ef151bdfce7cd0344e27643446f2509823b43432a64292661a6de86ceb26a53'


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def read(path):
    return json.loads(Path(path).read_text())


def write(path, obj):
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(obj, indent=2, sort_keys=True) + '\n')


def flags(mask, base):
    require(isinstance(mask, int) and not isinstance(mask, bool) and 0 <= mask <= MAX_MASK, 'invalid genome')
    return base + [f for i, f in enumerate(FEATURES) if mask & (1 << i)]


def ablation_masks():
    return [1 << i for i in range(len(FEATURES))] + [HYBRID_MASK, MAX_MASK]


def score(rows, name):
    def eligible(r):
        return r['result'] in ('SAT', 'UNSAT') and r['verified'] and not r['timed_out'] and 0 <= r['elapsed'] <= 60
    observations = [row['solvers'][name] for row in rows]
    return {'solved': sum(eligible(r) for r in observations),
            'par2': sum(r['elapsed'] if eligible(r) else 120 for r in observations) / len(rows),
            'losses': sorted(row['instance'] for row in rows if eligible(row['solvers']['control']) and not eligible(row['solvers'][name])),
            'gains': sorted(row['instance'] for row in rows if not eligible(row['solvers']['control']) and eligible(row['solvers'][name]))}


def rank(mask, result):
    return (len(result['losses']), -result['solved'], result['par2'], mask.bit_count(), mask)


def evolve(evaluate, population=6, generations=4, seed=33033):
    """Deterministic candidate generation given measured training outcomes."""
    require(2 <= population <= 16 and 1 <= generations <= 8, 'evolution bounds')
    rng = random.Random(seed)
    pending = ablation_masks()[:population]
    archive, history = {}, []
    for generation in range(generations):
        pending = [m for m in pending if m and m not in archive]
        if not pending:
            break
        measured = evaluate(pending, generation)
        require(set(measured) == set(pending), 'incomplete evaluation')
        for m, result in measured.items():
            require(math.isfinite(result['par2']) and result['par2'] >= 0 and result['solved'] >= 0, 'invalid score')
            archive[m] = result
        ordered = sorted(archive, key=lambda m: rank(m, archive[m]))
        history.append({'generation': generation, 'measured': pending, 'ranking': ordered})
        if generation + 1 == generations:
            break
        elites = ordered[:min(3, len(ordered))]
        pending = []
        for _ in range(256):
            if len(pending) >= population:
                break
            a, b = rng.choice(elites), rng.choice(elites)
            mix = rng.randrange(MAX_MASK + 1)
            child = ((a & mix) | (b & (MAX_MASK ^ mix))) ^ (1 << rng.randrange(len(FEATURES)))
            if child and child not in archive and child not in pending:
                pending.append(child)
        # Bounded deterministic fallback ensures novelty even after collisions.
        for child in range(1, MAX_MASK + 1):
            if len(pending) >= population:
                break
            if child not in archive and child not in pending:
                pending.append(child)
    require(bool(archive), 'no measured genome')
    best = min(archive, key=lambda m: rank(m, archive[m]))
    return {'winner_mask': best, 'archive': {str(k): v for k, v in archive.items()}, 'history': history,
            'population': population, 'generations': generations, 'seed': seed,
            'training_only': True, 'promotion_authorized': False}


def identities(items):
    return {(key, str(row[key]).lower()) for row in items for key in ('sha256', 'gbd_hash', 'isohash2') if row.get(key)}


def manifest_items(doc):
    return doc.get('instances', doc.get('candidates', []))


def validate_manifest(items):
    require(bool(items) and len({r['name'] for r in items}) == len(items), 'duplicate/empty manifest')
    require(len({r['sha256'] for r in items}) == len(items), 'duplicate CNF content')
    for r in items:
        require(r['expected'] in ('SAT', 'UNSAT') and re.fullmatch(r'[0-9a-f]{64}', r['sha256']), 'invalid truth/hash')
        p = Path(r['path'])
        require(not p.is_absolute() and '..' not in p.parts, 'unsafe manifest path')


def select_holdout(catalog, public_rows, spec, excluded):
    """Blind selection from independently published reference outcomes.

    Family/label quotas and runtime margin are fixed in the spec before search.
    Catalog provides exact CNF hashes and GBD/isomorphism identifiers.
    """
    quota = spec['per_family']; margin = spec['public_margin_seconds']
    families = spec['families']; solver = spec['public_solver']
    require(isinstance(quota, int) and 1 <= quota <= 50 and 0 < margin <= 30, 'invalid selection quota/margin')
    require(len(families) >= 2 and len({x['name'] for x in families}) == len(families), 'duplicate families')
    require(all(x['expected'] in ('SAT', 'UNSAT') for x in families), 'invalid family truth')
    require(sum(x['expected'] == 'SAT' for x in families) == sum(x['expected'] == 'UNSAT' for x in families), 'unbalanced quota')
    public = {}
    for row in public_rows:
        if row['solver'] != solver:
            continue
        key = row['gbd_hash'].lower()
        require(key not in public, 'duplicate public result')
        seconds = float(row['seconds'])
        require(math.isfinite(seconds) and seconds >= 0, 'invalid public runtime')
        public[key] = (row['result'], seconds)
    require(bool(public), 'missing published solver observations')
    validate_manifest(catalog)
    selected, used = [], set(excluded)
    for family in families:
        count = 0
        for row in sorted(catalog, key=lambda r: (r['gbd_hash'], r['sha256'])):
            if row['family'] != family['name'] or row['expected'] != family['expected']:
                continue
            require(re.fullmatch(r'[0-9a-f]{32}', row['gbd_hash']) and re.fullmatch(r'[0-9a-f]{16}', row['isohash2']), 'missing GBD/isomorphism identity')
            keys = identities([row])
            if used & keys:
                continue
            outcome = public.get(row['gbd_hash'])
            if not outcome or outcome[0] != row['expected'] or outcome[1] > margin:
                continue
            selected.append(row); used.update(keys); count += 1
            if count == quota:
                break
        require(count == quota, 'insufficient public-margin cases in ' + family['name'])
    validate_manifest(selected)
    return selected


def source_commit():
    return subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()


def run_campaign(a, masks, name, external=False):
    from mixed_campaign import validate_record
    base = read(ROOT / 'evidence/core-v19-baseline.json')['flags'] + ['--experimental-quotient-reach']
    manifest = Path(a.manifest).resolve(); items = read(manifest)['instances']; validate_manifest(items)
    current = source_commit(); binary = str(Path(a.binary).resolve())
    require(bool(re.fullmatch(r'[0-9a-f]{40}', current)), 'missing checkout identity')
    require(not subprocess.check_output(['git', 'status', '--porcelain', '--untracked-files=no'], cwd=ROOT, text=True).strip(), 'tracked checkout not clean')
    arms = [{'name': 'control', 'kind': 'satsolv', 'binary': binary, 'source_commit': current, 'flags': base}]
    names = {}
    for j, mask in enumerate(masks):
        arm = 'candidate' if j == 0 else 'g' + str(mask)
        require(mask not in names, 'duplicate genome'); names[mask] = arm
        arms.append({'name': arm, 'kind': 'satsolv', 'binary': binary, 'source_commit': current, 'flags': flags(mask, base)})
    if external:
        arms += [{'name': 'legacy', 'kind': 'satsolv', 'binary': str(Path(a.legacy_binary).resolve()), 'source_commit': V22, 'flags': base},
                 {'name': 'kissat', 'kind': 'kissat', 'binary': str(Path(a.kissat).resolve()), 'source_commit': KISSAT, 'flags': []}]
    folder = Path(a.output).resolve() / name
    require(not folder.exists(), 'refusing to overwrite experiment evidence')
    folder.mkdir(parents=True)
    cfg = folder / 'config.json'; result = folder / 'result.json'
    write(cfg, {'manifest_sha256': sha(manifest), 'instance_count': len(items), 'arms': arms})
    subprocess.run([sys.executable, str(ROOT/'tools/mixed_campaign.py'), '--manifest', str(manifest), '--config', str(cfg),
                    '--root', str(Path(a.root).resolve()), '--drat-trim', str(Path(a.drat_trim).resolve()), '--lrat-check', str(Path(a.lrat_check).resolve()),
                    '--time-limit', '60', '--verification-time-limit', '300', '--memory-gib', '4', '--seed', '1',
                    '--minimum-solves', '0', '--order-offset', str(a.order_offset), '--output', str(result)], cwd=ROOT, check=True)
    d = read(result); rows = d['rows']; pins = d['pins']; env = d['environment']
    require(d['certification']['passed'] and not d['certification']['violations'], 'certification')
    require(pins['harness_commit'] == current and pins['manifest_sha256'] == sha(manifest), 'harness/manifest identity')
    require((env['solver_seconds'], env['proof_seconds'], env['memory_gib'], env['seed'], env['order_offset']) == (60, 300, 4, 1, a.order_offset), 'budget/order contract')
    require(len(rows) == len(items), 'incomplete benchmark')
    actual_arms = pins['config']['arms']
    require(len(actual_arms) == len(arms), 'arm count')
    for actual, expected in zip(actual_arms, arms):
        require(all(actual[k] == expected[k] for k in ('name', 'kind', 'binary', 'source_commit', 'flags')), 'arm drift')
        require(actual['binary_sha256'] == sha(expected['binary']), 'binary drift')
    for key, path in [('drat_trim_sha256', a.drat_trim), ('lrat_check_sha256', a.lrat_check)]:
        require(pins[key] == sha(path), 'checker drift')
    for row, item in zip(rows, items):
        require((row['instance'], row['sha256'], row['expected']) == (item['name'], item['sha256'], item['expected']), 'case drift')
        require(set(row['solvers']) == {x['name'] for x in arms}, 'arm coverage')
        for arm in arms:
            record = row['solvers'][arm['name']]
            require(record['kind'] == arm['kind'] and validate_record(record, item['expected']) is None, 'invalid solver record')
    return {m: score(rows, n) for m, n in names.items()}, d


def screen_valid(report, manifest, kissat_hash, checker_hash):
    doc = read(manifest); items = doc['instances']
    require(all(re.fullmatch(r'[0-9a-f]{64}', doc.get(k, '')) for k in ('selection_spec_sha256', 'public_results_sha256')) and doc.get('source_url', '').startswith('https://'), 'unfrozen holdout provenance')
    require(report['manifest_sha256'] == sha(manifest) and report['kissat_sha256'] == kissat_hash and report['kissat_commit'] == KISSAT and report['drat_trim_sha256'] == checker_hash, 'screen provenance')
    require(report['solver_seconds'] == 30 and report['proof_seconds'] == 300 and report['memory_gib'] == 4 and report['seed'] == 1, 'screen resource contract')
    rows = report['rows']; require(len(rows) == len(items), 'incomplete screen')
    for row, item in zip(rows, items):
        require(row['name'] == item['name'] and row['sha256'] == item['sha256'] and row['result'] == item['expected'], 'screen truth/identity')
        require(row['exit_code'] == (10 if item['expected'] == 'SAT' else 20) and row['verified'] and not row['timed_out'] and not row['crashed'] and math.isfinite(row['elapsed']) and 0 <= row['elapsed'] <= 30, 'screen margin or proof failure')
    return True


def screen(a):
    import benchmark
    import tempfile
    items = read(a.manifest)['instances']; validate_manifest(items)
    binary = Path(a.kissat).resolve(); verifier = Path(a.drat_trim).resolve()
    report = {'manifest_sha256': sha(a.manifest), 'kissat_commit': KISSAT, 'kissat_sha256': sha(binary), 'drat_trim_sha256': sha(verifier),
              'solver_seconds': 30, 'proof_seconds': 300, 'memory_gib': 4, 'seed': 1, 'rows': []}
    target = Path(a.output); require(not target.exists(), 'screen evidence already exists')
    with tempfile.TemporaryDirectory() as td:
        work = Path(td)
        for item in items:
            cnf = (Path(a.root)/item['path']).resolve(); require(sha(cnf) == item['sha256'], 'CNF hash mismatch')
            proof = work/'case.drat'; proof.unlink(missing_ok=True)
            r = benchmark.run_cmd([str(binary), '--seed=1', str(cnf), str(proof)], 30, 4*1024**3)
            result = 'TIMEOUT' if r['timed_out'] else benchmark.classify(r['stdout'])
            verified = False; evidence = {}
            if result == 'SAT' and r['exit_code'] == 10:
                verified, evidence = benchmark.verify_sat(ROOT/'tools/check_model.py', cnf, r['stdout'], work)
            elif result == 'UNSAT' and r['exit_code'] == 20:
                verified, evidence = benchmark.verify_unsat(verifier, cnf, proof, 300)
            report['rows'].append({'name': item['name'], 'sha256': item['sha256'], 'result': result, 'verified': verified,
                                   'exit_code': r['exit_code'], 'elapsed': r['elapsed'], 'timed_out': r['timed_out'], 'crashed': r['crashed'], 'verification': evidence})
            write(target, report)
    screen_valid(report, a.manifest, sha(binary), sha(verifier))


def confirm(a, mask, holdout=False):
    if holdout:
        training = read(a.selection); require(training['training_only'] and training['winner_mask'] == mask, 'unfrozen candidate')
        require(training['training_manifest_sha256'] == sha(a.training_manifest), 'training provenance')
        require(not identities(read(a.training_manifest)['instances']) & identities(read(a.manifest)['instances']), 'train/holdout overlap')
        screen_valid(read(a.screen_report), a.manifest, sha(a.kissat), sha(a.drat_trim))
    else:
        require(sha(a.manifest) == DEV, 'development confirmation requires frozen 30')
    baseline = read(ROOT/'evidence/core-v19-baseline.json')
    reports = []; identity = None
    for repeat in range(3):
        a.order_offset = repeat
        _, d = run_campaign(a, [mask], 'confirm-' + str(repeat), external=True)
        rows = d['rows']; arms = d['pins']['config']['arms']
        signature = ([x['binary_sha256'] for x in arms], d['pins']['drat_trim_sha256'], d['pins']['lrat_check_sha256'], {k: v for k,v in d['environment'].items() if k != 'order_offset'})
        require(identity is None or identity == signature, 'repeat environment drift'); identity = signature
        metrics = {arm: score(rows, arm) for arm in ('control','candidate','legacy','kissat')}
        eligible_names = {r['instance'] for r in rows if r['solvers']['candidate']['result'] in ('SAT', 'UNSAT') and r['solvers']['candidate']['verified'] and not r['solvers']['candidate']['timed_out'] and r['solvers']['candidate']['elapsed'] <= 60}
        legacy_names = {r['instance'] for r in rows if r['solvers']['legacy']['result'] in ('SAT', 'UNSAT') and r['solvers']['legacy']['verified'] and not r['solvers']['legacy']['timed_out'] and r['solvers']['legacy']['elapsed'] <= 60}
        historical = holdout or (len(eligible_names) >= 17 and set(baseline['solved_instances']) <= eligible_names)
        c, k, v = metrics['candidate'], metrics['kissat'], metrics['legacy']
        passed = historical and not c['losses'] and legacy_names <= eligible_names and c['solved'] > k['solved'] and c['par2'] < k['par2'] and c['par2'] <= v['par2'] and c['par2'] <= metrics['control']['par2']
        reports.append({'repeat': repeat, 'metrics': metrics, 'historical_retention': historical, 'legacy_losses': sorted(legacy_names-eligible_names), 'passed': passed})
    out = {'mask': mask, 'holdout': holdout, 'reports': reports, 'all_repeats_pass': all(r['passed'] for r in reports),
           'general_sota_established': False, 'promotion_authorized': False}
    write(Path(a.output)/'confirmation.json', out)
    require(out['all_repeats_pass'], 'paired confirmation failed; preserve current baseline')


def main():
    p = argparse.ArgumentParser(description=__doc__); sub = p.add_subparsers(dest='command', required=True)
    for cmd in ('ablate', 'evolve', 'confirm', 'validate'):
        q = sub.add_parser(cmd)
        for key in ('manifest','root','binary','drat-trim','lrat-check','output'):
            q.add_argument('--'+key, type=Path, required=True)
        q.add_argument('--order-offset', type=int, default=0)
        if cmd == 'evolve':
            q.add_argument('--population',type=int,default=6);q.add_argument('--generations',type=int,default=4)
        if cmd in ('confirm','validate'):
            for key in ('legacy-binary','kissat','selection'):
                q.add_argument('--'+key,type=Path,required=True)
            if cmd == 'validate':
                q.add_argument('--training-manifest',type=Path,required=True);q.add_argument('--screen-report',type=Path,required=True)
    q = sub.add_parser('freeze-holdout')
    for key in ('catalog','public-results','spec','output'):
        q.add_argument('--'+key,type=Path,required=True)
    q.add_argument('--exclude',type=Path,nargs='+',required=True)
    q = sub.add_parser('screen')
    for key in ('manifest','root','kissat','drat-trim','output'):
        q.add_argument('--'+key,type=Path,required=True)
    a = p.parse_args()
    if a.command == 'freeze-holdout':
        spec = read(a.spec);require(spec['public_results_sha256'] == sha(a.public_results) and spec['catalog_sha256'] == sha(a.catalog), 'public source/catalog pin')
        require(spec['public_source_url'].startswith('https://'), 'missing public source provenance')
        exclusions = [ROOT/'benchmarks/competition_manifest.json', ROOT/'benchmarks/holdout_screen_v2.json', ROOT/'benchmarks/xor_ablation_2026.json', *a.exclude]
        excluded = set().union(*(identities(manifest_items(read(x))) for x in exclusions))
        with a.public_results.open(newline='') as f:
            selected = select_holdout(read(a.catalog)['instances'], list(csv.DictReader(f)), spec, excluded)
        require(not a.output.exists(), 'holdout already frozen')
        write(a.output, {'count': len(selected), 'instances': selected, 'selection_spec_sha256': sha(a.spec), 'public_results_sha256': sha(a.public_results), 'source_url': spec['public_source_url'], 'excluded_sha256': [sha(x) for x in exclusions]})
    elif a.command == 'screen':
        screen(a)
    elif a.command in ('ablate','evolve'):
        require(sha(a.manifest) == DEV, 'research training restricted to frozen development corpus')
        require(not a.output.exists(), 'research output already exists')
        if a.command == 'ablate':
            measured, _ = run_campaign(a, ablation_masks(), 'ablation')
            write(a.output/'ablation.json', {'metrics': measured, 'promotion_authorized': False})
        else:
            def evaluate(masks, generation):
                a.order_offset = generation
                return run_campaign(a, masks, 'generation-'+str(generation))[0]
            result = evolve(evaluate, a.population, a.generations)
            result.update({'training_manifest_sha256': sha(a.manifest), 'source_commit': source_commit(), 'binary_sha256': sha(a.binary)})
            write(a.output/'selection.json', result)
    else:
        selection = read(a.selection)
        require(selection['training_only'] and selection['source_commit'] == source_commit() and selection['binary_sha256'] == sha(a.binary) and selection['training_manifest_sha256'] == DEV, 'candidate selection/source pin')
        require(not a.output.exists(), 'confirmation output already exists')
        confirm(a, selection['winner_mask'], a.command == 'validate')


if __name__ == '__main__':
    main()
