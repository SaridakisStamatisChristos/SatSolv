#!/usr/bin/env python3
"""Independent original-CNF verification of scheduled, live BVA."""
import argparse
import itertools
import json
import random
import subprocess
import tempfile
from pathlib import Path
import benchmark

def truth(n, clauses):
    return any(all(any((lit > 0) == bits[abs(lit)-1] for lit in c) for c in clauses)
               for bits in itertools.product((False, True), repeat=n))

def rectangle(offset=0, signs=None):
    if signs is None:
        signs = [1]*8
    return [(signs[a]*(a+offset), signs[b]*(b+offset))
            for a in range(1,4) for b in range(4,8)]

def pigeonhole(p, h, offset):
    def v(i,j): return offset + i*h + j + 1
    clauses=[tuple(v(i,j) for j in range(h)) for i in range(p)]
    clauses += [(-v(i,j),-v(k,j)) for j in range(h) for i in range(p) for k in range(i+1,p)]
    return clauses

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--satsolv',type=Path,required=True)
    p.add_argument('--drat-trim',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    binary=a.satsolv.resolve()
    verifier=a.drat_trim.resolve()
    checker=Path(__file__).resolve().parent/'check_model.py'
    rng=random.Random(58291)
    records=[]
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        def run(name,n,clauses,expected,flags,expect_commit,expect_restart=False):
            cnf=root/'original.cnf'; proof=root/'trace.drat'; stats=root/'stats.json'
            cnf.write_text(f'p cnf {n} {len(clauses)}\n'+''.join(' '.join(map(str,c))+' 0\n' for c in clauses))
            proof.unlink(missing_ok=True);stats.unlink(missing_ok=True)
            result=subprocess.run([str(binary),str(cnf),'--proof',str(proof),'--stats-json',str(stats),*flags],
                                  capture_output=True,text=True,timeout=60)
            observed=benchmark.classify(result.stdout)
            if observed!=expected or result.returncode!=(10 if expected=='SAT' else 20):
                raise RuntimeError(f'{name}: result {observed}, expected {expected}; {result.stderr}')
            counts=json.loads(stats.read_text())
            if expect_commit and counts['bva_live_commits']<1:
                raise RuntimeError(f'{name}: expected live factoring commit')
            if not expect_commit and counts['bva_live_commits']!=0:
                raise RuntimeError(f'{name}: unexpected live commit')
            if expect_restart and (counts['restarts']<1 or counts['conflicts']<100):
                raise RuntimeError(f'{name}: missing restart-triggered execution')
            if counts['bva_live_work']>8000000 or counts['bva_live_rounds']>16 or counts['bva_variables_added']>16:
                raise RuntimeError(f'{name}: budget violation')
            if expected=='SAT':
                ok,details=benchmark.verify_sat(checker,cnf,result.stdout,root)
            else:
                ok,details=benchmark.verify_unsat(verifier,cnf,proof,300)
            if not ok: raise RuntimeError(f'{name}: independent verifier {details}')
            records.append({'name':name,'truth':expected,'flags':flags,'stats':counts,'verified':True})
        common=['--no-congruence','--experimental-target-phases','--experimental-reason-bump']
        live=['--experimental-inprocess-bva','--bva-live-start','0']
        for i in range(80):
            signs=[1]+[rng.choice([-1,1]) for _ in range(7)]
            clauses=rectangle(signs=signs)
            # Disjoint two-variable UNSAT gadget forces search, never root units.
            if i%2:
                clauses.extend([(8,9),(8,-9),(-8,9),(-8,-9)])
            else:
                clauses.extend([(8,9),(-8,10),(-9,10)])
            expected='SAT' if truth(10,clauses) else 'UNSAT'
            run(f'control-{i}',10,clauses,expected,common,False)
            run(f'live-{i}',10,clauses,expected,common+live,True)
            run(f'zero-budget-{i}',10,clauses,expected,common+live+['--bva-live-budget','0'],False)
        # Native restoration interaction: original signed-equivalence domain
        # must be restored after projecting out a search-time extension.
        clauses=rectangle()+[(8,-9),(-8,9),(8,10)]
        run('congruence-then-live',10,clauses,'SAT',live,True)
        clauses=rectangle()+rectangle(7)+[(15,-16),(-15,16)]
        run('startup-and-live',16,clauses,'SAT',live+['--experimental-bva-multicenter','--bva-budget','250'],True)
        # Force the first transformation after genuine search, not startup.
        clauses=rectangle()+pigeonhole(7,6,7)
        run('restart-php',49,clauses,'UNSAT',common+['--experimental-inprocess-bva','--bva-live-start','1'],True,True)
        report={'status':'PASS','certified_observations':len(records),'observations':records}
        a.output.write_text(json.dumps(report,indent=2)+'\n')
        print(f'PASS: {len(records)} independently certified live-BVA observations')
if __name__=='__main__': main()
