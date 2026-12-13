#!/usr/bin/env python3
"""Resolve identities and archive source bytes; never run a solver or tune on final data."""
import argparse,bz2,gzip,hashlib,json,lzma,re,tarfile,tempfile,urllib.request
from pathlib import Path
from x_dataset import verify

ROOT=Path(__file__).resolve().parents[1]/'benchmarks'
CAP_SOURCE=512*1024**2
CAP_CNF=2*1024**3

def require(ok,why):
    if not ok:raise ValueError(why)
def digest(path):
    h=hashlib.sha256()
    with path.open('rb') as f:
        for b in iter(lambda:f.read(1<<20),b''):h.update(b)
    return h.hexdigest()
def save(path,data):
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_text(json.dumps(data,indent=2,sort_keys=True)+'\n')
def copy_bounded(src,dst,limit):
    count=0
    while True:
        chunk=src.read(1<<20)
        if not chunk:break
        count+=len(chunk)
        require(count<=limit,'byte cap exceeded')
        dst.write(chunk)
    return count
def download(url,path,limit):
    req=urllib.request.Request(url,headers={'User-Agent':'SatSolv-X/1.0','Accept-Encoding':'identity'})
    with urllib.request.urlopen(req,timeout=90) as r,path.open('wb') as out:
        require(r.geturl().startswith('https://'),'non-HTTPS final source')
        info={'requested_url':url,'final_url':r.geturl(),'content_type':r.headers.get('Content-Type','')}
        info['source_bytes']=copy_bounded(r,out,limit)
    info['source_sha256']=digest(path)
    return info
def dataset():
    verify()
    rows=json.loads((ROOT/'x2026-split.json').read_text())['rows']
    official=(ROOT/'x2026-official.uri').read_text().splitlines()
    require(len(official)==400,'official URI coverage')
    urls={}
    for url in official:
        match=re.fullmatch(r'http[s]?://benchmark-database\.de/file/([a-f0-9]{32})',url.strip())
        require(match is not None,'official URI shape')
        identity=match.group(1)
        require(identity not in urls,'duplicate official URI')
        urls[identity]='https://benchmark-database.de/file/'+identity
    require(set(urls)=={r['gbd_hash'] for r in rows},'official set mismatch')
    return rows,urls
def resolve(item,url,root):
    source=root/'source';cnf=root/'instance.cnf'
    info=download(url,source,CAP_SOURCE)
    with source.open('rb') as f:magic=f.read(6)
    if magic.startswith(b'\xfd7zXZ\x00'):opener,encoding=lzma.open,'xz'
    elif magic.startswith(b'\x1f\x8b'):opener,encoding=gzip.open,'gzip'
    elif magic.startswith(b'BZh'):opener,encoding=bz2.open,'bzip2'
    else:opener,encoding=open,'plain'
    with opener(source,'rb') as f,cnf.open('wb') as out:
        count=copy_bounded(f,out,CAP_CNF)
    header=None
    with cnf.open('rb') as f:
        for i in range(100000):
            line=f.readline(1<<20)
            if not line:break
            line=line.strip()
            if not line or line.startswith(b'c'):continue
            match=re.fullmatch(rb'p\s+cnf\s+([0-9]+)\s+([0-9]+)',line)
            require(match is not None,'not a DIMACS header')
            header=list(map(int,match.groups()));break
    require(header is not None,'missing DIMACS header')
    return dict(item,**info,encoding=encoding,cnf_bytes=count,cnf_sha256=digest(cnf),variables=header[0],clauses=header[1],status='RESOLVED')
def selection(rows,mode,shard):
    selected=[r for r in rows if r['split'] in ('train','validation')]
    if mode=='pilot':
        result=[]
        for split in ('train','validation'):
            families=set()
            for r in selected:
                if r['split']==split and r['family'] not in families:
                    result.append(r);families.add(r['family'])
                    if len(families)==4:break
            require(len(families)==4,'pilot family coverage')
        return result
    require(0<=shard<12,'shard')
    return selected[shard::12]
def run(a):
    rows,urls=dataset()
    selected=selection(rows,a.mode,a.shard)
    out=[]
    for item in selected:
        try:
            with tempfile.TemporaryDirectory() as td:
                rec=resolve(item,urls[item['gbd_hash']],Path(td))
        except Exception as e:
            rec=dict(item,status='FAILED',error=type(e).__name__+': '+str(e))
        out.append(rec)
        save(a.output,{'mode':a.mode,'shard':a.shard,'rows':out,'passed':False})
        print(item['gbd_hash'],rec['status'],rec.get('error',''),flush=True)
    passed=all(r['status']=='RESOLVED' for r in out)
    save(a.output,{'mode':a.mode,'shard':a.shard,'rows':out,'passed':passed})
    require(passed,'resolution incomplete: no replacement authorized')
def aggregate(a):
    rows,urls=dataset();expected=[r for r in rows if r['split'] in ('train','validation')]
    actual={}
    for shard in range(12):
        data=json.loads((a.directory/f'x-resolve-{shard}.json').read_text())
        require(data['passed'] and data['mode']=='shard' and data['shard']==shard,'shard status')
        subset=selection(rows,'shard',shard)
        require(len(data['rows'])==len(subset),'shard coverage')
        for x,y in zip(data['rows'],subset):
            require(all(x[k]==v for k,v in y.items()) and x['status']=='RESOLVED','case identity')
            require(x['requested_url']==urls[y['gbd_hash']] and x['gbd_hash'] not in actual,'source identity')
            require(all(re.fullmatch('[a-f0-9]{64}',x[k]) for k in ('source_sha256','cnf_sha256')),'hash shape')
            require(0<x['source_bytes']<=CAP_SOURCE and 0<x['cnf_bytes']<=CAP_CNF,'byte accounting')
            actual[x['gbd_hash']]=x
    require(set(actual)=={r['gbd_hash'] for r in expected},'complete training/validation coverage')
    save(a.output,{'status':'RESOLVED','count':len(expected),'rows':[actual[r['gbd_hash']] for r in expected],'final_data_accessed':False})
def archives(a):
    pins=json.loads((ROOT/'x2026-comparators.json').read_text())
    out=[]
    for arc in pins['archives']:
        with tempfile.TemporaryDirectory() as td:
            p=Path(td)/'source.tar.xz'
            url='https://raw.githubusercontent.com/satcompetition/2026/'+pins['official_commit']+'/'+arc['path']
            info=download(url,p,arc['bytes'])
            require(info['source_bytes']==arc['bytes'],'archive length')
            git=hashlib.sha1()
            git.update(('blob '+str(arc['bytes'])+'\0').encode())
            with p.open('rb') as f:
                for chunk in iter(lambda:f.read(1<<20),b''):git.update(chunk)
            require(git.hexdigest()==arc['git_blob'],'official git blob mismatch')
            names=[]
            with tarfile.open(p,'r:xz') as tar:
                for member in tar:
                    require(len(names)<100000,'archive entry cap')
                    names.append({'name':member.name,'size':member.size,'type':member.type.decode('ascii','replace')})
            out.append(dict(arc,**info,members=names))
            print(arc['author'],info['source_sha256'],len(names),flush=True)
    save(a.output,{'status':'INVENTORIED','archives':out,'built':False,'executed':False})
def main():
    p=argparse.ArgumentParser();sub=p.add_subparsers(dest='command',required=True)
    r=sub.add_parser('resolve');r.add_argument('--mode',choices=('pilot','shard'),required=True);r.add_argument('--shard',type=int,default=0);r.add_argument('--output',type=Path,required=True)
    g=sub.add_parser('aggregate');g.add_argument('--directory',type=Path,required=True);g.add_argument('--output',type=Path,required=True)
    v=sub.add_parser('archives');v.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    {'resolve':run,'aggregate':aggregate,'archives':archives}[a.command](a)
if __name__=='__main__':main()
