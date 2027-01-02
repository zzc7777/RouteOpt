"""Diagnostic only. A fixed cross-section of small and large reached states.

Pick by current visible size, then original event order. Cold time is never
used for selection. The full panel reports include failures and missing days.
Never point this tool at an external cohort. It does not generate trajectories.
"""
from pathlib import Path
from collections import defaultdict,Counter
import argparse,math
from build25 import OUT,HERE,f,pr,guard
import run25,legacy25,panel25,nds25
req=pr.req

SYNTH=('nds','layout','windows')
KNOWN=('legacy200','legacy800','half200','half800','new18','active18')
GROUPS=dict(quick=['legacy200','legacy800','new18','half200','half800','nds','windows'],
            full=['legacy200','legacy800','active18','half200','half800',*SYNTH],
            synth=list(SYNTH), shift=['new18','active18'])
CUT=30

def collect(group):
    req(group in SYNTH+KNOWN,'undeclared dev source')
    if group in SYNTH:
        home=OUT/group/'valid'
        panel=f.read(home/'inputs.json')
        req(nds25.identify(panel['design'])==group and panel['design']['split']=='valid' and
            all(c['split']=='valid' and f.sha(c['file'])==c['sha'] for c in panel['cases']),
            'unknown validation input')
        days,states,refs=nds25.capture(panel,True)
        for case,state,path,sha in states.values():
            truth=refs[case['case']]
            yield case['parent'],state[0],path,sha,truth.get(state[0])
    else:
        home=OUT/'cohorts'/group
        meta=f.read(home/'capture.json')
        cases=meta['cases']
        if group.startswith(('legacy','half')):
            import halfdays25
            size=int(group[-3:])
            expected=halfdays25.sources(size)[0] if group.startswith('half') else legacy25.sources(size)
            req(cases==expected['cases'],'wrong historical cohort')
            with legacy25.exposed(cases):panel25.capture(home,meta,True)
        else:
            req(meta['rep']==18 and cases==panel25.cases(list(cases),18),'wrong dev parents')
            panel25.capture(home,meta,True)
        truth=f.read(home/'verified_bounds.json')
        for key,t in f.read(home/'states.json')['states'].items():
            yield t['parent'],t['stage'],OUT/'inputs'/(key+'.dat'),t['sha'],truth.get(key)

def selected(names,position,check):
    blocks=defaultdict(list);counts=Counter();pool=0
    for name in names:
        for parent,stage,path,sha,bound in collect(name):
            pool+=1
            if bound is None:
                counts['unsolved_record']+=1
                continue
            with path.open('rt',encoding='ascii') as stream:
                hdr=stream.readline().split()
            req(int(hdr[0])==stage and len(hdr)==14 and hdr[-1]=='-1','bad event')
            n=int(hdr[6])
            key='mx_'+name+'_'+pr.checked(parent.lower())+'_'+str(stage)
            blocks[(name,parent,n>=CUT)].append((stage,key,path,sha,n,float(bound)))
    if names==GROUPS['shift']:
        # Compare only changed histories on identical physical problems,
        # commitments, dispatched plans, visible sets and old price vectors.
        import memory25
        earlier,later=names
        one,two=memory25.read(earlier),memory25.read(later)
        same,changed=memory25.compare(one,two)
        counts['different_state']=len(changed)
        def history(path):
            lines=path.read_bytes().splitlines()
            head=lines[0].split()
            n,u,p,c,g=map(int,head[6:11])
            start=n+u+2+p
            return lines[start:start+c],lines[start+c:start+c+g]
        filtered=defaultdict(list)
        for (name,parent,large),bucket in sorted(blocks.items()):
            if name!=earlier:continue
            other={z[0]:z for z in blocks.get((later,parent,large),[])}
            for t in bucket:
                stage,key,path,sha,n,bound=t
                if (parent,stage) not in same or stage not in other:continue
                alt=other[stage]
                f.close(bound,alt[-1])
                if sha==alt[3]:continue
                r1,p1=history(path)
                r2,p2=history(alt[2])
                if p1!=p2 or len(r1)!=2000 or len(r2)!=2000 or r1==r2:continue
                counts['matched_new_pool']+=1
                filtered[earlier,parent,large].append(t)
                filtered[later,parent,large].append(alt)
        blocks=filtered
    picks=[]
    for (name,parent,large),bucket in sorted(blocks.items()):
        ordered=sorted(bucket)
        j=min(len(ordered)-1,int(len(ordered)*position/100))
        stage,key,path,sha,n,bound=ordered[j]
        req(f.sha(path)==sha,'source drift')
        dest=OUT/'inputs'/(pr.checked(key)+'.dat')
        f.publish(dest,path.read_bytes(),check)
        info=dict(parent=parent,stage=stage,sha=sha,split='val',source=name,n=n,bound=bound)
        pr.snapshot(key,info)
        picks.append((key,info))
        counts['large' if large else 'small']+=1
    # A different arm begins each pack. Do not group by solver time.
    import random
    random.Random(250109+position).shuffle(picks)
    req(len(set(k for k,v in picks))==len(picks)>0,'duplicate states')
    print('Reached',pool,'diagnostic stratified sample',dict(counts),'n split',CUT,flush=True)
    return dict(picks),dict(reached=pool,**counts)

def schedule(keys,methods,passes,pack):
    tasks=[]
    for i in range(0,len(keys),pack):
        j=i//pack%len(methods)
        tasks.append([1,keys[i:i+pack],methods[j:]+methods[:j]])
    if passes==2:tasks+=[[2,k[::-1],a[::-1]]for _,k,a in tasks[::-1]]
    return tasks

def summarize(home,plan,check):
    rows=f.rows(home/'trials.csv')
    arms=plan['arms']
    states=plan['states']
    groups=defaultdict(dict)
    for v in rows:
        m,k,p=v['arm'],v['block'],int(v['pass_id'])
        req(m in arms and k in states and v['input_sha']==states[k]['sha'] and
            1<=p<=plan['passes'] and m not in groups[p,k],'wrong row')
        if v['status']=='Optimal':f.close(v['ub'],states[k]['bound'])
        groups[p,k][m]=v
    req(len(groups)==plan['passes']*len(states) and
        all(g.keys()==arms.keys()for g in groups.values()),'missing comparison')
    outputs=[]
    def report(name,keys):
        if not keys:return
        def s(m,key):return math.fsum(float(groups[t][m][key]) for t in keys)/plan['passes']
        a=s('A','score')
        record=[]
        for m in arms:
            score=s(m,'score')
            loss=sum(groups[t]['A']['status']=='Optimal' and groups[t][m]['status']!='Optimal' for t in keys)
            stats=dict(group=name,arm=m,states=len(keys)//plan['passes'],score=score,
                       savings_pct=100*(1-score/a) if a else None,
                       lost=loss,lp=s(m,'lp'),heuristic=s(m,'light_s')+s(m,'heavy_s'),
                       exact=s(m,'exact_s'),network=s(m,'infer'),build=s(m,'build')+s(m,'offer'))
            outputs.append(stats)
            record.append((m,round(score,3),round(stats['savings_pct'],1),loss))
        print(name,len(keys)//plan['passes'],record)
    report('all',list(groups))
    for name in plan['sources']:report(name,[t for t in groups if states[t[1]]['source']==name])
    for high in (False,True):
        report('large' if high else 'small',[t for t in groups if (states[t[1]]['n']>=CUT)==high])
    f.publish(home/'strata.csv',f.table(outputs),check)

def main():
    p=argparse.ArgumentParser()
    p.add_argument('action',choices=('run','verify'))
    p.add_argument('name')
    p.add_argument('--group',choices=tuple(GROUPS),default='quick')
    p.add_argument('--position',type=int,choices=(25,50,75),default=50)
    p.add_argument('--methods',nargs='+')
    p.add_argument('--passes',type=int,choices=(1,2),default=1)
    p.add_argument('--pack',type=int,choices=range(1,41),default=8)
    a=p.parse_args()
    check=a.action=='verify'
    guard(not check)
    path=OUT/'runs'/pr.checked(a.name)
    req(path.resolve()==path,'redirected run')
    with f.exclusive(OUT):
        if check:
            plan=f.read(path/'plan.json')
            req(plan['kind']=='diagnostic' and plan['sources']==GROUPS[plan['group']],'wrong diagnostic')
            states,counts=selected(plan['sources'],plan['position'],True)
            req(states==plan['states'] and counts==plan['counts'] and plan['schedule']==schedule(
                list(states),list(plan['arms']),plan['passes'],plan['pack']),'different sample')
        else:
            methods=a.methods
            req(methods and methods[0]=='A'and len(set(methods))==len(methods)>=2,'A first and unique methods')
            arms={m:run25.flags(m)for m in methods}
            hashes=run25.fingerprint(arms)
            for v in [__file__,panel25.__file__,legacy25.__file__,nds25.__file__,HERE/'halfdays25.py',HERE/'memory25.py']:
                h=Path(v).resolve()
                hashes[str(h)]=f.sha(h)
            sources=GROUPS[a.group]
            states,counts=selected(sources,a.position,False)
            plan=dict(kind='diagnostic',group=a.group,sources=sources,counts=counts,position=a.position,
                      pack=a.pack,passes=a.passes,states=states,arms=arms,hashes=hashes,trace=False,
                      schedule=schedule(list(states),methods,a.passes,a.pack))
        run25.archive(plan['hashes'],check)
        f.publish(path/'plan.json',f.encoded(plan),check)
        run25.fixed(path,plan,check)
        summarize(path,plan,check)

if __name__=='__main__':main()
