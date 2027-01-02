"""Recheck local evidence after a new build without rerunning any solver."""
from run24 import OUT, pr, req, f, fixed, continuous
from pathlib import Path
import argparse, statistics, collections, math
def audit(name):
    home=OUT/'runs'/pr.checked(name)
    spec=f.read(home/'plan.json')
    rev=OUT/'revisions'
    for p,v in spec['hashes'].items():
        path=Path(p)
        options=[path]+[d/path.name for d in rev.iterdir() if d.is_dir()] if rev.is_dir() else [path]
        req(any(q.is_file() and f.sha(q)==v for q in options),'missing pinned evidence '+str(p))
    if spec['kind']=='day':
        continuous(home,spec,True)
        return
    req(all(pr.SPLIT[x['parent']]=='val' and x['split']=='val' for x in spec['states'].values()),'split')
    fixed(home,spec,True)
    if spec['trace']:return
    rows=f.rows(home/'trials.csv')
    data=collections.defaultdict(list)
    for r in rows:data[r['block'],r['arm']].append(float(r['score']))
    parents=sorted(set(r['parent']for r in rows))
    print('Global total, paired wins, parent sensitivity excluding each parent')
    for m in list(spec['arms'])[1:]:
        grouped=collections.defaultdict(list)
        for k,meta in spec['states'].items():
            req(len(data[k,'A'])==len(data[k,m])==spec['passes'],'missing pass')
            grouped[meta['parent']].append((statistics.mean(data[k,'A']),statistics.mean(data[k,m])))
        def sum_over(exc):
            points=[p for a in grouped if a!=exc for p in grouped[a]]
            a=sum(p[0] for p in points)
            return 100*(1-sum(p[1]for p in points)/a)
        flat=[p for g in grouped.values()for p in g]
        biggest=max(flat,key=lambda v:v[0])
        others=flat.copy();others.remove(biggest)
        print(m,'wins',sum(a>b for a,b in flat),'/',len(flat),
              'by-parent A/method',[(k,round(sum(a for a,b in grouped[k]),3),
                    round(sum(b for a,b in grouped[k]),3)) for k in parents])
        print('saving %',round(sum_over(None),2),'without each parent',
              {k:round(sum_over(k),2)for k in parents},
              'without slowest A stage',round(100*(1-sum(b for a,b in others)/sum(a for a,b in others)),2))
def check_disclosure(path,stream,stage,expected=None):
    """Offline only. Verify the mask against the raw stream, including 50/75-customer derivatives."""
    from test_repair import projected
    events={int(r[0]):tuple(map(float,r[1:]))for r in (line.split() for line in stream.decode('utf-8-sig').splitlines())
            if len(r)==8 and r[0].isdigit()}
    times=sorted({v[-1]for v in events.values()})
    lines=path.read_text('ascii').splitlines()
    h=lines[0].split()
    t,previous=float(h[1]),float(h[-2])
    req(0 in events and 0<stage<len(times) and int(h[0])==stage and h[-1]=='-1','invalid event')
    f.close(t,times[stage]);f.close(previous,times[stage-1])
    plan,x,starts,cust,depot=projected(path)
    req(all(tuple(v)==events[i][:-1] and events[i][-1]<=t for i,v in cust.items()),'unrevealed request')
    req((expected is None or expected==x) and events[x][-1]==t and
        all(events[i][-1]<=previous for i in cust if i!=x),'wrong disclosure')
    n,m,p,k,q,b=map(int,h[6:12])
    anchors=[int(r.split()[1])for r in lines[1+n:2+n+m]]
    req(all(events[i][-1]<=previous for i in anchors),'future committed point')
    j=2+n+m
    old=set(map(int,lines[-1].split()))
    req(len(old)==b and all(events[i][-1]<=previous for i in old),'future in history')
    req(all(set(map(int,r.split()[2:]))<=old for r in lines[j:j+p]),'future in plan')
    req(all(set(map(int,r.split()[4:]))<=old for r in lines[j+p:j+p+k]),'future in pool')
    req(all(int(r.split()[0])in old for r in lines[j+p+k:j+p+k+q]),'future in dual')
    return len(events)-1

def disclosures(names):
    import zipfile
    from build24 import HERE
    archive=pr.ROOT/'output/history-memory-17/study.zip'
    path=OUT/'training/useful1/examples.json'
    req(f.sha(archive)==pr.up.ZIP_SHA and f.sha(path)==f.read(HERE/'models/useful1/fit.json')['examples'],
        'historical input archive')
    counts=collections.Counter()
    parents=set()
    with zipfile.ZipFile(archive) as z:
        for parent,k,digest,x,files in f.read(path):
            req(pr.SPLIT[parent]=='train' and k.split('_')[0]==parent,'training split')
            parents.add(parent)
            filename,index=k.rsplit('_',1)
            raw=z.read('prior/inputs/'+filename+'.txt')
            data=pr.ROOT/'build/hp22/inputs'/(k+'.dat')
            req(f.sha(data)==digest,'teacher snapshot')
            counts[check_disclosure(data,raw,int(index),x)]+=1
    print('Training parents',len(parents),'states by original size',dict(counts))
    folder=pr.ROOT/f.EVENT
    manifest=folder/'manifest.csv'
    req(f.digest(manifest.read_bytes().replace(b'\r\n',b'\n'))==
        f.read(pr.V1/'protocol.json')['reference_only']['manifest_sha256_lf'],'event manifest')
    cases={r['file']:r['file_sha256'] for r in f.rows(manifest)}
    checked={}
    for name in names:
        spec=f.read(OUT/'runs'/pr.checked(name)/'plan.json')
        for k,item in spec.get('states',{}).items():
            req(item['parent'] not in parents and pr.SPLIT[item['parent']]=='val' and
                item['parent']==k.split('_')[0],'fixed split')
            req(checked.setdefault(k,item['sha'])==item['sha'],'conflicting history')
            filename=k.rsplit('_',1)[0]+'.txt'
            req(filename in cases and Path(filename).name==filename,'validation stream')
            raw=(folder/filename).read_bytes()
            data=OUT/'inputs'/(pr.checked(k)+'.dat')
            req(f.digest(raw)==cases[filename] and f.sha(data)==item['sha'],'fixed hashes')
            req(check_disclosure(data,raw,item['stage'])==100,'validation size')
    print('Distinct validation snapshots with original disclosures checked',len(checked))

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('--disclosures',action='store_true')
    cli.add_argument('runs',nargs='+')
    args=cli.parse_args()
    pr.WORK=OUT
    if args.disclosures:disclosures(args.runs)
    for k in args.runs:audit(k)
