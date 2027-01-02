"""Portable, solver-free recheck of the published round-24 development sample."""
import argparse
import collections
import csv
import hashlib
import io
import json
import math
import zipfile
from pathlib import Path

HERE=Path(__file__).resolve().parent
EVIDENCE=HERE/'evidence.zip'

def require(condition,why):
    if not condition:raise ValueError(why)

def sha(raw):
    return hashlib.sha256(raw).hexdigest()

def pack(names):
    # Packing is local only. The full audit checks original receipts, routes and bounds.
    import audit24 as local
    local.pr.WORK=local.OUT
    files={}
    index={}
    for name in names:
        require(name not in index,'duplicate name')
        home=local.OUT/'runs'/local.pr.checked(name)
        spec=local.f.read(home/'plan.json')
        require(spec['passes']==1 and (not spec['trace'] or name.startswith('probe_')),
                'single-pass timings or order probe only')
        local.audit(name)
        methods={m:{k:(Path(v).parent.name if k=='HP_MODEL24' else v)
                    for k,v in flags.items()} for m,flags in spec['arms'].items()}
        manifest={('/'.join(Path(p).parts[-2:]) if Path(p).name=='policy.txt' else Path(p).name):v
                  for p,v in spec['hashes'].items()}
        day=spec['kind']=='day'
        panel=spec['cases'] if day else spec['states']
        source={k:{a:b for a,b in v.items() if a!='file'} for k,v in panel.items()}
        data=dict(kind=spec['kind'],methods=methods,rep=spec['rep'],source=source,
                  build=manifest,plan_sha=local.f.sha(home/'plan.json'),files={})
        for file in (['days.csv','events.csv'] if day else ['trials.csv']):
            raw=(home/file).read_bytes()
            files[name+'/'+file]=raw
            data['files'][file]=sha(raw)
        if spec['trace']:
            block,=panel
            orders={}
            for m in methods:
                if m=='A':continue
                arm=home/'p1'/block/m
                folder=arm/local.f.read(arm/'receipt.json')['folder']
                orders[m]=local.f.rows(folder/'submitted.csv')
            data['order']=orders
        index[name]=data
    files['index.json']=json.dumps(index,indent=2).encode()
    # No binary, model, customer input, training labels or local paths.
    buf=io.BytesIO()
    with zipfile.ZipFile(buf,'w') as z:
        for key,raw in sorted(files.items()):
            z.writestr(zipfile.ZipInfo(key),raw,compress_type=zipfile.ZIP_DEFLATED,compresslevel=9)
    verify(io.BytesIO(buf.getvalue()))
    with EVIDENCE.open('xb') as file:file.write(buf.getvalue())
    print('Evidence SHA256',sha(EVIDENCE.read_bytes()))

def check_fixed(spec,read):
    rows=read('trials.csv')
    methods=spec['methods']
    cells=collections.defaultdict(dict)
    for r in rows:
        name,m=r['block'],r['arm']
        item=spec['source'][name]
        require(item['split']=='val' and item['sha']==r['input_sha'] and item['parent']==r['parent']
                and int(r['stage'])==item['stage']>0 and r['pass_id']=='1','fixed input mismatch')
        require(m in methods and m not in cells[name],'duplicate or unknown method')
        t=float(r['bp'])+float(r['copy'])
        ok=r['status']=='Optimal'
        require(0<=t<=float(r['outer'])+1.e-5 and
                math.isclose(float(r['score']),min(t,45.) if ok else 45.,abs_tol=1e-8),'stage clock')
        cells[name][m]=r
    require(cells.keys()==spec['source'].keys(),'missing states')
    for g in cells.values():
        require(g.keys()==methods.keys(),'incomplete pairing')
        certified=[float(r['ub']) for r in g.values() if r['status']=='Optimal']
        require(not certified or max(certified)-min(certified)<1e-4,'unequal optimal costs')
    if spec.get('order'):
        # These are instrumented diagnostic records, never included in time savings.
        block,=cells
        g=cells[block]
        a,b=spec['order']
        def sequence(k):
            return [(int(r['start']),tuple(map(int,r['seq'].split('.'))),float(r['rc']))
                    for r in spec['order'][k]]
        x,y=sequence(a),sequence(b)
        require(len(x)==int(g[a]['addH'])==int(g[b]['addH'])==len(set(x)) and
                sorted(x)==sorted(y) and all(t[2]<-1.e-5 for t in x),'order probe set')
        if x==y:require(all(g[a][k]==g[b][k] for k in ('nodes','it','exact','root_it')),'path')
        print('  Same column set and reduced costs. Same order:',x==y)
        for m in (a,b):print(' ',m,'iterations',g[m]['it'],'nodes',g[m]['nodes'])
        return {}
    return {m:(len(cells),sum(g[m]['status']=='Optimal' for g in cells.values()),
               math.fsum(float(g[m]['score']) for g in cells.values())) for m in methods}

def check_days(spec,read):
    data={}
    events=collections.defaultdict(list)
    for e in read('events.csv'):
        events[e['parent'],e['arm']].append(e)
    for r in read('days.csv'):
        key=r['parent'],r['arm']
        require(key not in data and r['pass_id']=='1' and int(r['rep'])==spec['rep'],'repeated trajectory')
        stages=events[key]
        require([int(z['stage']) for z in stages]==list(range(int(r['reached'])+1)),'event chain')
        for z in stages:
            require(math.isclose(float(z['seconds']),float(z['bp'])+float(z['copy']),abs_tol=1e-8),'clock')
        t=math.fsum(float(z['seconds'])for z in stages[1:])
        require(math.isclose(float(r['dyn_s']),t,abs_tol=1e-8) and
                math.isclose(float(r['total_s']),t+float(stages[0]['seconds']),abs_tol=1e-8),'day clock')
        if r['complete']=='1':
            require(len(stages)==spec['source'][key[0]]['planned']+1 and int(r['served'])==100
                    and all(z['status']=='Optimal' for z in stages),'incomplete day')
        data[key]=r
    require(data.keys()==events.keys()=={(p,m)for p in spec['source'] for m in spec['methods']},'day pairing')
    done=lambda p,m:data[p,m]['complete']=='1'
    common=[p for p in spec['source'] if all(done(p,m)for m in spec['methods'])]
    print('Completed/attempted counts refer to all days. Time totals below use only common days:',common)
    if len(common)!=len(spec['source']):
        for m in spec['methods']:
            if m=='A':continue
            paired=[p for p in spec['source'] if done(p,'A') and done(p,m)]
            if set(paired)==set(common):continue
            base,cur=[math.fsum(float(data[p,key]['dyn_s']) for p in paired)for key in ('A',m)]
            if base>0:
                print('  Pair with A only:',m,paired,f'{base:.5f}s -> {cur:.5f}s',f'{100*(1-cur/base):+.2f}%')
        print('  All-method common days only:')
    return {m:(len(spec['source']),sum(done(p,m) for p in spec['source']),
               math.fsum(float(data[p,m]['dyn_s']) for p in common)) for m in spec['methods']}

def verify(file):
    with zipfile.ZipFile(file) as z:
        index=json.loads(z.read('index.json'))
        for name,spec in index.items():
            def read(filename):
                raw=z.read(name+'/'+filename)
                require(sha(raw)==spec['files'][filename],'table changed')
                return list(csv.DictReader(io.StringIO(raw.decode('utf-8-sig'))))
            print(name,spec['kind'],'r'+str(spec['rep']))
            total=(check_days if spec['kind']=='day' else check_fixed)(spec,read)
            if not total:continue
            a=total['A'][2]
            for m,(n,k,t) in total.items():
                print(f'  {m} {k}/{n} {t:.5f}s', f'{100*(1-t/a):+.2f}%' if a else 'n/a')

if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--pack',nargs='+',help='local use only, create a new evidence.zip after full audit')
    args=cli.parse_args()
    if args.pack:pack(args.pack)
    else:verify(EVIDENCE)
