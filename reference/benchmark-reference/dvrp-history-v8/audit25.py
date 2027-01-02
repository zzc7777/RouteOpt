"""Verify archived paired development experiments without invoking old binaries."""
from build25 import pr,f,EXE,OUT,HERE,BASE
import test25,run24 as prior
from pathlib import Path
import collections,csv,json,math,statistics,argparse

check=pr.req
def validate(name):
    home=OUT/'runs'/pr.checked(name)
    check(home.resolve()==home,'run path')
    spec=f.read(home/'plan.json')
    check(spec['kind'] in ('fixed','trace','validation'),'fixed states only')
    manifest=spec['hashes']
    rev=OUT/'revisions'/f.digest(f.encoded(manifest))
    check(f.read(rev/'paths.json')==manifest,'revision')
    for p,h in manifest.items():
        path=Path(p)
        target=path if path.suffix=='.dll' else rev/h/path.name
        check(f.sha(target)==h,'artifact '+p)
    if spec['kind']=='validation':
        from panel25 import capture
        cohort=OUT/'cohorts'/pr.checked(spec['cohort'])
        check(f.sha(cohort/'states.json')==spec['source'] and f.sha(cohort/'capture.json')==spec['capture'],
              'cohort changed')
        capture(cohort,f.read(cohort/'capture.json'),True)
        meta={k:dict(input_sha=v['sha'],parent=v['parent'])for k,v in f.read(cohort/'states.json')['states'].items()}
    else:
        check(f.sha(prior.NIGHT/'trials.csv')==prior.LOG_HASH,'changed archive')
        meta={r['block']:r for r in f.rows(prior.NIGHT/'trials.csv')if r['arm']=='A'}
    rows=f.rows(home/'trials.csv')
    sig=f.sha(home/'plan.json')
    refs=collections.defaultdict(dict);n=0
    for i,(p,keys,order) in enumerate(spec['schedule']):
        snapshots=[]
        for k in keys:
            item=spec['states'][k]
            check(meta[k]['input_sha']==item['sha'] and meta[k]['parent']==item['parent']
                  and pr.SPLIT[item['parent']]=='val','validation identity')
            snapshots.append(pr.snapshot(k,item))
        source=home/'packs'/f'{i}.dat'
        check(source.read_bytes()==b''.join(a.read_bytes().rstrip()+b'\n'for a,b in snapshots),'pack')
        check(set(order)==set(spec['arms']) and len(order)==len(set(order)),'missing methods')
        for m in order:
            env=dict(spec['arms'][m],HP_PACK25=str(len(keys)))
            dest=home/f'p{p}'/f'b{i}'/m
            folder,zs,receipt=pr.trial(dest,[p,keys,m],sig,source,env,'replay',True)
            mode=env.get('HP_EDIT25')
            check((folder/'edits25.csv').exists()==bool(mode),'edit presence')
            edits=f.rows(folder/'edits25.csv') if mode else [None]*len(keys)
            for k,(path,state),z,a in zip(keys,snapshots,zs,edits,strict=True):
                r=rows[n];n+=1
                check((str(p),m,k,spec['states'][k]['sha'],spec['states'][k]['parent'])==
                      tuple(r[h]for h in ('pass_id','arm','block','input_sha','parent')),'row key')
                score=f.inspect(z,state,env['HP_METHOD'],refs[k])
                check(z['chosen']==env['HP_METHOD'] and float(r['score'])==score,'method or time')
                check(all(str(z[j])==r[j] for j in z.keys()&r.keys()-{'score'}),'raw stage row')
                check(all(not int(z[j])for j in ('network20','actions20','alt_added','early20','later20','addD')),'other components')
                if mode:
                    check(mode==a['mode'] and a['stage']==z['stage'] and
                          all(a[j]==r[j]for j in a.keys()&r.keys()) and int(a['offered'])+int(a.get('child_offers',0))==int(z['addH']) and
                          int(a['net'])==int(mode=='net' and int(a['variants'])>0) and not int(a['failed']),'edit row')
                    if spec['trace']:
                        test25.audit(path,folder,a)
                        witnesses(folder,env,a,path)
                else:
                    check(not int(z['addH']) and not int(z['touched']),'cold')
    check(n==len(rows)==len(spec['states'])*len(spec['arms'])*spec['passes'],'records')
    print(name,n,'verified',manifest[str(EXE)][:12])
    return rows,spec

def witnesses(folder,env,summary,path):
    """Rebuild retained complete-route union independently from logged physical IDs."""
    h=int(env['HP_FAN25']);scope=env.get('HP_ROWS25')
    rows=f.rows(folder/'variants25.csv')
    if env.get('HP_INHERIT25'):check(all(not int(z['fresh']) for z in rows),'projection contains an arrival')
    if not h or scope=='D':
        check(int(summary['routes'])==int(summary['edges'])==0,'unexpected overlap')
        return
    seen=collections.Counter();arcs=collections.defaultdict(set)
    taken=set()
    event=test25.projected(path)[1] if env.get('HP_PICK25') else None
    count=0
    for item in rows:
        q=list(map(int,item['seq'].split('.')))
        k=int(item['start'])
        order=tuple(i for i in q if i!=event)
        if event is not None and order in taken:continue
        rows_covered=q+([-k]if k else [])
        edges=list(zip(q,q[1:]))+([(-k,q[0])]if k else [])
        if scope=='W':
            take=any(seen[i]<h for i in rows_covered)
            seen.update(rows_covered)
        elif scope=='U':take=True
        else:take=all(v in arcs[u]or len(arcs[u])<h for u,v in edges)
        if not take:continue
        if event is not None:taken.add(order)
        count+=1
        for u,v in edges:arcs[u].add(v)
    check(count==int(summary['routes']) and sum(len(v)for u,v in arcs.items()if u>0)==int(summary['edges']),
          'unwitnessed historical transition')

def summarize(sets,methods=None,compare=False):
    chosen=set.intersection(*(set(spec['arms'])for rows,spec in sets))
    if not methods:methods=['A']+sorted(chosen-{'A'})
    check(methods[0]=='A' and len(methods)==len(set(methods))>=2 and set(methods)<=chosen,'choose common arms')
    seen=collections.defaultdict(dict)
    same={}
    for rows,spec in sets:
        for m in methods:
            sig=spec['hashes'][str(EXE)],spec['arms'][m]
            check(same.setdefault(m,sig)==sig,'do not combine different kernels or policies')
        for t in rows:
            if t['arm']not in methods:continue
            g=seen[(t['input_sha'],t['pass_id'])]
            check(t['arm']not in g,'overlapping cohorts')
            g[t['arm']]=t
    check(all(set(g)==set(methods) for g in seen.values()),'unpaired')
    if compare:
        base={t['input_sha']:t for r in (13,14) for t in f.rows(pr.ROOT/f'build/hp24/runs/stable{r}/trials.csv')if t['arm']=='A'}
        check(set(base)=={k[0]for k in seen},'legacy inputs')
        keys=('lb','ub','status','it','nodes','root_it','exact','ng_changes')
        diff=sum(any(base[k[0]][j]!=v['A'][j]for j in keys)for k,v in seen.items())
        print('Matched r24 inputs',len(base),'different control paths',diff)
    groups=list(seen.values())
    parents=sorted({g['A']['parent'] for g in groups})
    worst=max(groups,key=lambda g:float(g['A']['score']))['A']['input_sha']
    def total(m,k='score',items=groups):return math.fsum(float(g[m][k]) for g in items)
    def saving(m,items=groups):return 100*(1-total(m,items=items)/total('A',items=items))
    print(len(groups),'pairs by parent',parents)
    for m in methods:
        by=[saving(m,[g for g in groups if g['A']['parent']==p])for p in parents]
        proof=sum(g[m]['status']=='Optimal' for g in groups)
        lost=sum(g[m]['status']!='Optimal' and g['A']['status']=='Optimal'for g in groups)
        wins=sum(float(g[m]['score'])<float(g['A']['score'])for g in groups)
        print(m,'seconds %.4f saving %.2f%%'%(total(m),saving(m)),'proofs/lost/wins',proof,lost,wins)
        print('  LP, heuristics, exact, editing',*(round(t,3)for t in
              (total(m,'lp'),total(m,'light_s')+total(m,'heavy_s'),total(m,'exact_s'),total(m,'build')+total(m,'offer'))))
        print('  by parent',[round(t,2)for t in by],'median %.2f'%statistics.median(by))
        if len(parents)>1:
            print('  excluding slowest input %.2f, min leave-one-parent-out %.2f'%(
                saving(m,[g for g in groups if g['A']['input_sha']!=worst]),
                min(saving(m,[g for g in groups if g['A']['parent']!=p])for p in parents)))
        rr='R'+m[1:]
        if rr not in methods:rr=rr.split('_',1)[0]
        if m.startswith('N') and rr in methods and total('A')>total(m):
            print('  vs rule %.2f%% incremental share %.2f%%'%(100*(1-total(m)/total(rr)),
                  100*(total(rr)-total(m))/(total('A')-total(m))))

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('names',nargs='+')
    cli.add_argument('--methods',nargs='+')
    cli.add_argument('--compare24',action='store_true')
    opt=cli.parse_args()
    pr.WORK=OUT
    summarize([validate(name)for name in opt.names],opt.methods,opt.compare24)
