#!/usr/bin/env python3
"""Executable regression cases and exhaustive tiny-formula differential oracle."""
import itertools,tempfile
from pathlib import Path
from check_model_stream import check

def main():
    with tempfile.TemporaryDirectory() as td:
        cnf=Path(td)/'case.cnf';model=Path(td)/'model'
        def test(formula,witness,want):
            cnf.write_text(formula);model.write_text(witness)
            try:got=check(cnf,model)
            except ValueError:got=False
            assert got==want,(formula,witness,got,want)
        sat='s SATISFIABLE\nv 1 0\n'
        cases=[
            ('p cnf 1 1\n1 0\n',sat,True),
            ('c comment\np cnf 1 1\n-1 0\n',sat,False),
            ('p cnf 2 2\n1\n-2 0 1 0\n',sat,True),
            ('p cnf 2 1\n2 0\n',sat,False),
            ('p cnf 2 1\n1 2 0\n',sat,True),
            ('p cnf 1 1\n1 0\n','s SATISFIABLE\nv 1 -1 0\n',False),
            ('p cnf 1 1\n1 0\n','s SATISFIABLE\nv 2 0\n',False),
            ('p cnf 1 1\n1 0\n','v 1 0\n',False),
            ('p cnf 1 1\n1 0\n',sat+sat,False),
            ('p cnf 1 1\np cnf 1 1\n1 0\n',sat,False),
            ('p cnf 1 1\n1\n',sat,False),
            ('p cnf 1 2\n1 0\n',sat,False),
            ('p cnf 1 1\n2 0\n',sat,False),
            ('p cnf 1 1\n0\n',sat,False),
            ('p cnf 0 0\n','s SATISFIABLE\nv 0\n',True),
            ('1 0\n',sat,False)]
        for c in cases:test(*c)
        checked=0
        clauses=[(),(1,),(-1,),(2,),(-2,),(1,2),(-1,2),(1,-2),(-1,-2),(1,-1)]
        for c1,c2 in itertools.product(clauses,repeat=2):
            for vals in itertools.product((0,1,-1),repeat=2):
                assigned={i+1:v for i,v in enumerate(vals) if v}
                want=all(any(assigned.get(abs(l),0)==(1 if l>0 else -1) for l in c) for c in (c1,c2))
                formula='p cnf 2 2\n'+''.join(' '.join(map(str,c))+' 0\n' for c in (c1,c2))
                witness='s SATISFIABLE\nv '+' '.join(str(i*v) for i,v in assigned.items())+' 0\n'
                test(formula,witness,want);checked+=1
        print('PASS streaming model checker:',len(cases),'edge cases and',checked,'independent oracle cases')
if __name__=='__main__':main()
