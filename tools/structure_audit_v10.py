#!/usr/bin/env python3
"""Read-only, bounded structural analysis of the frozen CNF input.
Expected result and benchmark name are not consumed by the feature extractor."""
import argparse,collections,hashlib,itertools,json,math
from pathlib import Path

def read(path):
    clauses=[];pending=[];n=None
    for line in path.open():
        if line.startswith('c') or not line.strip():continue
        if line.startswith('p'):
            _,kind,vs,cs=line.split();assert kind=='cnf';n=int(vs);continue
        for word in line.split():
            x=int(word)
            if x:pending.append(x)
            else:
                clauses.append(pending);pending=[]
    assert n is not None and not pending
    return n,clauses

def parity(patterns):
    rows=[]
    for support,mask in patterns.items():
        odd=sum(1<<i for i in range(1<<len(support)) if i.bit_count()%2)
        even=((1<<(1<<len(support)))-1)^odd
        if mask&odd==odd:rows.append((support,0))
        if mask&even==even:rows.append((support,1))
    return rows

def elimination(rows):
    basis={};count=0;bad=0;max_fill=0
    for support,rhs in rows:
        mask=sum(1<<(v-1) for v in support)
        while mask:
            p=mask.bit_length()-1
            if p not in basis:
                basis[p]=(mask,rhs);max_fill=max(max_fill,mask.bit_count());break
            m,r=basis[p];mask^=m;rhs^=r;count+=1
        if not mask and rhs:bad+=1
        if count>2000000:return {'bounded':True,'rank':len(basis),'contradictions':bad,'max_fill':max_fill}
    return {'bounded':False,'rank':len(basis),'contradictions':bad,'max_fill':max_fill,'xor_operations':count}

def audit(path):
    n,raw=read(path);widths=collections.Counter();freq=collections.Counter();patterns=collections.defaultdict(int);guards=collections.defaultdict(dict)
    csets=collections.Counter();guard_limit=2000000;guard_visits=0
    for c in raw:
        c=sorted(set(c),key=abs)
        if any(-l in c for l in c):continue
        widths[len(c)]+=1;freq.update(c)
        if 1<=len(c)<=6:
            vs=tuple(map(abs,c));mask=sum(1<<i for i,x in enumerate(c) if x<0)
            patterns[vs]|=1<<mask
        if 3<=len(c)<=7 and guard_visits+len(c)<=guard_limit:
            guard_visits+=len(c)
            for i,g in enumerate(c):
                tail=c[:i]+c[i+1:];vs=tuple(map(abs,tail));mask=sum(1<<j for j,x in enumerate(tail) if x<0)
                table=guards[g];table[vs]=table.get(vs,0)|(1<<mask)
        if len(c)<=8:csets[tuple(c)]+=1
    rows=parity(patterns)
    top=[]
    for g,table in guards.items():
        rr=parity(table)
        if rr:top.append((len(rr),g,rr))
    top.sort(key=lambda t:(-t[0],abs(t[1]),t[1]))
    report={'variables':n,'clauses':len(raw),'widths':dict(widths),'direct_rows':len(rows),'direct_widths':dict(collections.Counter(len(v) for v,r in rows)),'guard_visits':guard_visits,'guard_row_count':sum(x[0] for x in top),'guarded_top':[],'frequent_literals':freq.most_common(12),'max_occurrence':max(freq.values(),default=0),'duplicate_short_clauses':sum(v-1 for v in csets.values())}
    if n<=20000 and len(rows)<=4096:report['direct_elimination']=elimination(rows)
    for count,g,rr in top[:12]:
        row={'guard':g,'rows':count,'occurrences':freq[g],'widths':dict(collections.Counter(len(v) for v,r in rr))}
        if n<=20000 and len(rr)<=4096:row['elimination']=elimination(rr)
        report['guarded_top'].append(row)
    report['unit_count']=widths[1]
    report['small_clause_examples']=[c for c in raw[:16] if len(c)<=12]
    return report

def main():
    p=argparse.ArgumentParser();p.add_argument('--manifest',type=Path,required=True);p.add_argument('--root',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    reports=[]
    for row in json.loads(a.manifest.read_text())['instances']:
        cnf=a.root/row['path']
        assert hashlib.sha256(cnf.read_bytes()).hexdigest()==row['sha256']
        report={'input':row['name'],'sha256':row['sha256'],**audit(cnf)}
        print('STRUCTURE '+json.dumps(report),flush=True);reports.append(report)
    a.output.write_text(json.dumps(reports,indent=2)+'\n')
if __name__=='__main__':main()
