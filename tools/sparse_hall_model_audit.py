#!/usr/bin/env python3
"""Independent mathematical audit of signed greedy cover; not C++ execution."""
import itertools,random
from sparse_hall_check import fixture
from cardinality_check import rename
from parity_check import truth

def detect(cs):
    binary=set();groups=[];seen=set()
    for raw in cs:
        c=tuple(sorted(raw));ss=set(c)
        if len(c)!=len(ss) or any(-l in ss for l in c):continue
        if len(c)==2:binary.add(c)
        elif 3<=len(c)<=64 and c not in seen:seen.add(c);groups.append(c)
    for c in sorted(binary):
        if tuple(sorted(-l for l in c)) in binary:groups.append(c)
    groups+=list(dict.fromkeys(tuple(c) for c in cs if len(c)==1))
    degree={}
    for a,b in binary:
        degree[-a]=degree.get(-a,0)+1;degree[-b]=degree.get(-b,0)+1
    for order in range(3):
        ranked=sorted(groups,key=lambda g: ((len(g) if order==0 else -len(g)),
                       -sum(degree.get(l,0) for l in g))) if order!=2 else groups
        used=set();rows=[]
        for c in ranked:
            if used.intersection(map(abs,c)):continue
            rows.append(c);used.update(map(abs,c))
        cols=[]
        for row in rows:
            for l in row:
                choices=[j for j,col in enumerate(cols)
                         if all(x not in row and tuple(sorted((-x,-l))) in binary for x in col)]
                if choices:cols[max(choices,key=lambda j:len(cols[j]))].append(l)
                else:cols.append([l])
        # Exhaustive Hall subset oracle, independent of production matching.
        for k in range(2,len(rows)+1):
            for sub in itertools.combinations(rows,k):
                selected=set(itertools.chain.from_iterable(sub))
                adj=[col for col in cols if selected.intersection(col)]
                if len(adj)<k:
                    assert all(tuple(sorted((-x,-y))) in binary
                               for col in adj for x,y in itertools.combinations(col,2))
                    assert all(any(set(c)==set(raw) for raw in cs) for c in sub)
                    assert len(set(map(abs,selected)))==sum(map(len,sub))
                    return True
    return False

def main():
    for i in range(32):
        positive=i<12;n,cs=fixture(positive,15100+i,i)
        assert truth(n,cs)!=positive
        assert detect(cs)==positive,(i,cs)
    rng=random.Random(51915);found=0;random_sat=0
    for case in range(1200):
        n=rng.randint(2,9);cs=[]
        if case%2==0:
            for _ in range(rng.randint(1,25)):
                cs.append([rng.choice((-1,1))*rng.randint(1,n) for _ in range(rng.randint(1,4))])
        else:
            xs=list(range(1,n+1));rng.shuffle(xs);rows=[];k=0
            while k<n:
                w=rng.randint(1,min(4,n-k));rows.append(xs[k:k+w]);k+=w
            cs=[r[:] for r in rows]
            for row in rows:
                if len(row)==2:cs.append([-x for x in row])
            cs.extend([[-x,-y] for i,r in enumerate(rows) for s in rows[i+1:]
                       for x in r for y in s if rng.random()<.65])
            if case%3==0:cs.append([1,-1])
            n,cs=rename(n,cs,case)
        got=detect(cs);sat=truth(n,cs)
        assert not(got and sat),(case,cs)
        found+=got;random_sat+=sat
    print(f'PASS model audit: 32 fixtures, 1200 randomized formulas, {random_sat} SAT, {found} Hall deficits; no false refutations')
if __name__=='__main__':main()
