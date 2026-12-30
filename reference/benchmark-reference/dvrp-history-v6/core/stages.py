"""Compare fixed states from an unassisted day. Every arm solves the same inputs.

smoke is training-only. screen and fresh never use a test parent.
captured07/09 use recorded local development data. r09 also supports recorded09.zip.
archive03 is a separate explicit opt-in for the frozen historical comparison.
"""
from contextlib import nullcontext
from protocol import *
import checks

REPLAY=ROOT/'output/history-memory-22/replay.zip'
REPLAY_SHA='dd7ea061adf49ddb7b5933389088d53ab8266826f963e2eb9287fce07fa5100e'
PAIRED=('gate07','stress23')

def frame(panel):
    req(panel in PAIRED and f.sha(REPLAY)==REPLAY_SHA,'wrong development replay package')
    with zipfile.ZipFile(REPLAY) as z:meta=json.loads(z.read('index.json'))[panel]
    modes=arms()
    for m,flags in meta['methods'].items():
        local={k:f.sha(Path(v)) if k=='HP_MODEL22' else v for k,v in modes[m].items()}
        req(local==flags,'different comparison '+m)
    keys=meta['states']
    schedule=meta['schedule']
    req(len(keys)==(400 if panel=='gate07' else 23) and
        len(schedule)==len(keys)*len(meta['methods']) and
        set(map(tuple,schedule))=={(1,k,m) for k in keys for m in meta['methods']},'frame incomplete')
    return meta

def replay(panel,methods,verify):
    data=frame(panel)
    req(set(methods)<=set(data['methods']),'use listed methods for a frozen replay')
    states={}
    with zipfile.ZipFile(REPLAY) as z:
        for k,s in data['states'].items():
            raw=z.read(checked(k)+'.dat')
            put_state(states,k,s['parent'],s['stage'],raw,verify)
            req(states[k]==s,'different archived inputs')
    return states,[(k,m)for _,k,m in data['schedule'] if m in methods]


def archive(panel,verify):
    req(f.sha(ARCH)==up.ZIP_SHA,'wrong state archive')
    if panel=='smoke':
        keys=['rc205_r01_15','r205_r01_80','rc101_r01_20','r105_r01_60','c202_r01_2','rc202_r01_1']
        split='train'
    else:
        ref=V3.parent/'evidence/trials.csv'
        req(f.sha(ref)=='46c388c83584e8b1b054a059cc28247542b05faf86ec80487286128238f51edf','screen changed')
        keys=sorted({q['block'] for q in f.rows(ref) if q['panel'] in ('familydev','bridge19') and q['arm']=='A'})
        req(len(keys)==45,'screen')
        split='val'
    states={}
    with zipfile.ZipFile(ARCH) as data:
        manifest=json.loads(data.read('manifest17.json'))
        for key in keys:
            parent=checked(key).split('_')[0]
            req(SPLIT[parent]==split,'unexpected parent')
            name='inputs/'+key+'/input.dat'
            buf=data.read(name)
            req(f.digest(buf)==manifest[name],'corrupt input')
            f.publish(WORK/'inputs'/(key+'.dat'),buf,verify)
            states[key]=dict(parent=parent,split=split,stage=int(buf.split(None,1)[0]),sha=f.digest(buf))
    return states,[]

def prior_index(members):
    """Inventory only. All previously exposed r03 parents stay in the denominator."""
    parents={q['parent']:q for q in f.rows(V1/'parents.csv') if q['split']=='test'}
    days=[];entries=[]
    for p,z in sorted(parents.items()):
        n,planned=int(z['reached']),int(z['planned'])
        req(SPLIT[p]=='test' and z['recording']==p+'_r03' and 0<=n<=planned,'archive cohort')
        days.append(dict(parent=p,replicate=3,planned=planned,reached=n,not_reached=planned-n,
                         initial=z['initial_status'],end=z['end_status']))
        for j in range(1,n+1):
            k=p+'_r03_'+str(j)
            name='inputs/'+k+'/input.dat'
            entries.append((k,p,j,name,members[name]))
    names={x for x in members if re.fullmatch('inputs/[a-z0-9]+_r03_[0-9]+/input.dat',x)
           and x.split('/')[1].split('_')[0] in parents}
    req(len(parents)==24 and sum(int(v['reached']>0)for v in days)==18 and
        sum(v['planned'] for v in days)==1900 and len(entries)==1363 and
        names=={s[3]for s in entries},'different r03 coverage')
    return entries,days

def historical(verify):
    print('PREVIOUSLY EXPOSED r03 family. Do not tune. This run cannot establish blind generalization.')
    req(f.sha(ARCH)==up.ZIP_SHA,'wrong archived source')
    states={}
    with zipfile.ZipFile(ARCH) as archive:
        entries,days=prior_index(json.loads(archive.read('manifest17.json')))
        for key,p,stage,name,h in entries:
            raw=archive.read(name)
            head=raw.splitlines()[0].split()
            req(f.digest(raw)==h and len(head)==14 and int(head[0])==stage and head[-1]==b'-1','unmasked or stale input')
            f.publish(WORK/'inputs'/(checked(key)+'.dat'),raw,verify)
            states[key]=dict(parent=p,split='test',stage=stage,sha=h)
    return states,days

def released(spec):
    # A deliberately separate command, usable only after the study has been frozen.
    key=HERE/'selection.json'
    req(key.is_file(),'no frozen configuration for r03')
    choice=f.read(key)
    req(choice['scope']=='nonblind-r03' and list(spec['arms'])==choice['methods']
        and spec['seed']==122916 and choice['methods']==DEFAULT and choice['weights']==WEIGHTS
        and all((HERE/name).is_file() and f.sha(HERE/name)==val for name,val in choice['code'].items())
        and set(choice['code'])=={p.name for p in HERE.glob('*') if p.suffix in ('.inc','.py','.ps1')},
        'use frozen controls, code, models and ordering for this historical comparison')
    return f.sha(key)

def put_state(states,key,parent,stage,raw,verify):
    req(SPLIT[parent]=='val' and key not in states and stage>0,'wrong panel')
    req(raw.splitlines()[0].split()[-1]==b'-1','answer exposed')
    f.publish(WORK/'inputs'/(checked(key)+'.dat'),raw,verify)
    states[key]=dict(parent=parent,split='val',stage=stage,sha=f.digest(raw))
def recorded(panel,verify):
    states={};days=[]
    for tag in (['more09'] if panel=='captured09' else ['mem07','late07']):
        portable=REPLAY.with_name('recorded09.zip')
        packed=tag=='more09' and portable.is_file()
        if packed:
            req(f.sha(portable)=='9fbdf91f4ec3d43c83b26f593be58339c2e4660bd2b36584ce8a6d0bed8f1fc6',
                'changed r09 recordings')
        with (zipfile.ZipFile(portable) if packed else nullcontext()) as pack:
            manifest=(pack.read('twins.json') if pack else
                      (ROOT/'build/hp22/memory'/tag/'twins.json').read_bytes())
            req(f.digest(manifest)==SOURCE[tag],'unexpected development recording')
            directory=json.loads(manifest)
            for entry in directory['days']:
                p=entry['parent'];days.append(entry)
                req(p in MAIN and entry['reached']+entry['not_reached']==entry['planned'],'reached')
                found={t['stage']:k for k,t in directory['states'].items() if t['parent']==p}
                req(sorted(found)==list(range(1,entry['reached']+1)),'trajectory gap')
                for stage,key in sorted(found.items()):
                    name=checked(key)+'.dat'
                    raw=pack.read(name) if pack else (ROOT/'build/hp22/inputs'/name).read_bytes()
                    req(f.digest(raw)==directory['states'][key]['sha'],'record changed')
                    put_state(states,key,p,stage,raw,verify)
    req(sorted(q['parent'] for q in days)==sorted(MAIN),'recorded development parents')
    return states,days

def fresh(home,rep,parents,spec,verify):
    states={};days=[]
    cases=case_list(parents,rep)
    flags=dict(f.CONTROL,HP_METHOD='record')
    for k,c in cases.items():c.update(case=f'{k}_r{rep:02d}',known_layout=True)
    base=home/'capture'
    f.publish(base/'source.json',f.encoded(dict(cases=cases,flags=flags,protocol=spec)),verify)
    sig=f.sha(base/'source.json')
    for k,case in cases.items():
        if not verify and not (base/k/'receipt.json').exists():available()
        directory,stages,receipt=trial(base/k,k,sig,Path(case['file']),flags,'record',verify)
        day,blocks,baseline=f.recorded(case,directory)
        days.append(day)
        for st,raw,n in blocks:
            req(n==1,'only single-disclosure events')
            put_state(states,'cold_'+case['case']+'_'+str(st[0])+'_'+f.digest(raw)[:12],k,st[0],raw,verify)
        print('Captured',k,day['reached'],'/',case['planned'],day['end'],flush=True)
    req(states,'no reachable positive events')
    return states,days

def validate_pairs(rows, methods, passes):
    """Only compare the same positive state, identified by its input digest."""
    req(methods and methods[0]=='A' and len(set(methods))==len(methods) and passes in (1,2),
        'comparison design')
    states,observed={},set()
    target={(m,i) for m in methods for i in range(1,passes+1)}
    for r in rows:
        key=r['block']
        meta=(r['parent'],int(r['stage']),r['input_sha'])
        req(meta[1]>0 and meta==states.setdefault(key,meta),'different state or initial stage')
        pair=(key,r['arm'],int(r['repeat']))
        req(pair not in observed and pair[1:] in target,'unexpected method or duplicate pass')
        observed.add(pair)
    req(states and len(observed)==len(states)*len(target),'missing paired observation')
    req(len({meta[2] for meta in states.values()})==len(states),'same input twice')

def summary(rows,methods,passes):
    validate_pairs(rows,methods,passes)
    by=defaultdict(lambda:defaultdict(list))
    for r in rows:by[r['arm']][r['block']].append(r)
    cases=set(by['A'])
    parents=sorted({q['parent'] for q in rows})
    req(cases and len(rows)==len(cases)*passes*len(methods),'partial schedule')
    for m in methods:
        req(set(by[m])==cases and all(len(v)==passes for v in by[m].values()),'unmatched rows')
    def total(m,sub,key='score'):
        return math.fsum(mean(row[key] for row in by[m][c]) for c in sorted(sub))
    def solved(m,c):return all(r['status']=='Optimal' for r in by[m][c])
    def percent(a,b):return 100*(1-b/a) if a else None
    common=[c for c in cases if all(solved(m,c) for m in methods)]
    stats=[];family=[]
    for m in methods:
        a=total('A',cases);b=total(m,cases)
        groups=[]
        for p in parents:
            sub=[c for c in cases if by[m][c][0]['parent']==p]
            t=total(m,sub);control=total('A',sub)
            drop=percent(a-control,b-t) if len(parents)>1 else None
            family.append(dict(arm=m,parent=p,n=len(sub),solved=sum(solved(m,c) for c in sub),
                          seconds=t,saving=percent(control,t),without_parent=drop))
            if drop is not None:groups.append(drop)
        row=dict(arm=m,states=len(cases),solved=sum(solved(m,c) for c in cases),
             lost=sum(solved('A',c) and not solved(m,c) for c in cases),
             gained=sum(solved(m,c) and not solved('A',c) for c in cases),
             seconds=b,saving=percent(a,b),wins=sum(total(m,[c])<total('A',[c]) for c in cases),
             min_without_parent=min(groups) if groups else None,
             same_completed=len(common),common_saving=percent(total('A',common),total(m,common)))
        for field in ('bp','copy','outer','network20','lp','root','light_s','heavy_s','exact_s','nodes'):
            row[field]=total(m,cases,field)
        for col in ('graph_count','inference_count'):
            row[col]=sum(int(r.get(col,0)) for r in rows if r['arm']==m)
        stats.append(row)
    return stats,family

def contrasts(rows,methods,passes):
    """Pair on state and pass. Show incremental seconds without reassigning
    rule savings to learning. An ordered share is meaningful only vs the
    matched non-learning control with a positive net benefit over A."""
    validate_pairs(rows,methods,passes)
    pairs=defaultdict(dict)
    for r in rows:
        pairs[r['arm']][r['block'],int(r['repeat'])]=r
    keys=sorted(pairs['A'])
    def t(m,field='score'):
        return math.fsum(float(pairs[m][k][field]) for k in keys)/passes
    def ok(m,k):
        return pairs[m][k]['status']=='Optimal'
    out=[]
    for candidate in methods:
        family=candidate[:-1]
        if candidate.endswith('N'):
            rule='Q12' if family=='L22' else family
            comparisons=[('A','overall'),(rule+'R','learning'),(rule+'R2','stronger_matched'),
                         (family+'X','history'),('FG','previous_rule'),('QF8R','beam_rule')]
            if family=='L22':comparisons.append(('Q12N','added_training_loss'))
        elif candidate.endswith('R') and family+'D' in pairs:
            comparisons=[(family+'D','rule_history')]
        else:continue
        for control,meaning in comparisons:
            if control not in pairs or any(r['candidate']==candidate and r['control']==control for r in out):continue
            x=t(control);y=t(candidate);total=t('A')
            root=t(control,'root')-t(candidate,'root')
            bp=t(control,'bp')-t(candidate,'bp')
            calls=sum(int(r.get('inference_count',0)) for r in pairs[candidate].values())
            out.append(dict(candidate=candidate,control=control,comparison=meaning,
                  inference_count=calls,active=int(calls>0),
                  stages=len(keys)//passes,passes=passes,control_s=x,candidate_s=y,
                  saved_s=x-y,saving=100*(1-y/x) if x else None,
                  extra_points=100*(x-y)/total if total else None,
                  ordered_share=100*(x-y)/(total-y) if calls and meaning in ('learning','stronger_matched') and total>y else None,
                  root_saved_s=root,remaining_bp_saved_s=bp-root,copy_and_censor_s=x-y-bp,
                  lost_runs=sum(ok(control,k) and not ok(candidate,k) for k in keys),
                  gained_runs=sum(not ok(control,k) and ok(candidate,k) for k in keys)))
    return out

def configuration(panel,methods):
    spec=identify(methods)
    if panel=='smoke':
        for flags in spec['arms'].values():
            if flags.get('HP_LINK22'):flags['HP_CHECK22']='1'
    if panel in PAIRED:
        req(set(methods)<=set(frame(panel)['methods']),'method not in this comparison')
        spec['replay']=REPLAY_SHA
    spec['checks']=f.sha(Path(checks.__file__))
    return spec

def execute(home,spec,verify):
    panel=spec['panel']
    if panel=='archive03':
        req(released(spec)==spec['frozen'],'selection changed')
        states,days=historical(verify)
    elif panel in PAIRED:
        states,order=replay(panel,list(spec['arms']),verify)
        days=[]
    elif panel=='fresh':states,days=fresh(home,spec['replicate'],spec['parents'],spec,verify)
    elif panel.startswith('captured'):states,days=recorded(panel,verify)
    else:states,days=archive(panel,verify)
    modes=spec['arms'];passes=spec['passes']
    req(len(states)==len({v['sha']for v in states.values()}),'duplicate state')
    partition='test' if panel=='archive03' else 'train' if panel=='smoke' else 'val'
    seq=order if panel in PAIRED else cycle(states,list(modes),spec['seed'],partition)
    schedule=[[1,k,m] for k,m in seq]+([[2,k,m]for k,m in seq[::-1]] if passes==2 else [])
    f.publish(home/'plan.json',f.encoded(dict(spec=spec,states=states,days=days,schedule=schedule)),verify)
    sig=f.sha(home/'plan.json')
    rows=[];refs=defaultdict(dict);clock=0.
    physical={}
    try:
        for j,(repeat,key,m) in enumerate(schedule):
            if key not in physical:physical[key]=snapshot(key,states[key])
            source,state=physical[key]
            place=home/('p'+str(repeat))/key/m
            if not verify and not (place/'receipt.json').is_file() and (j%16==0 or time.time()-clock>8):
                available();clock=time.time()
            folder,stages,receipt=trial(place,[repeat,key,m],sig,source,modes[m],'replay',verify)
            z,=stages
            if panel=='smoke':checks.check(folder,modes[m],state)
            req(z['chosen']==modes[m]['HP_METHOD'] and int(z['fresh'])==1 and receipt['code']==0,'wrong method')
            score=f.inspect(z,state,modes[m]['HP_METHOD'],refs[key])
            req(z['status'] in ('Optimal','TimeLimit','ResourceLimit','NodeLimit','IterationLimit'),'solver error')
            measured=float(z['bp'])+float(z['copy'])
            f.close(score,min(45.,measured) if z['status']=='Optimal' else 45.)
            row=dict(block=key,parent=states[key]['parent'],stage=int(z['stage']),arm=m,repeat=repeat,
                     input_sha=states[key]['sha'],status=z['status'],score=score,outer=receipt['outer'],
                     graph_count=z['graph_count'],inference_count=z['inference_count'])
            for col in ('bp','copy','network20','lp','root','light_s','heavy_s','exact_s','nodes','it',
                        'simplex','lb','ub','root_it','root_cols','addH','ng_changes','cut_calls'):
                row[col]=float(z[col])
            rows.append(row)
            if not verify and (j+1)%32==0:
                print(j+1,'/',len(schedule),key,m,flush=True)
                write(home/'progress.csv',f.table(rows))
    finally:
        if not verify and rows:write(home/'progress.csv',f.table(rows))
    stats,parents=summary(rows,list(modes),passes)
    effects=contrasts(rows,list(modes),passes)
    for name,data in [('trials',rows),('summary',stats),('parents',parents),('reach',days),('effects',effects)]:
        if data:f.publish(home/(name+'.csv'),f.table(data),verify)
    print('Positive reachable states',len(states),'unreached',sum(d['not_reached'] for d in days) if days else 'sample',
          'passes',passes,'stage-zero excluded')
    print('arm completed lost_vs_A seconds saving% generated_graphs network_calls')
    for z in stats:print(z['arm'],z['solved'],z['lost'],round(z['seconds'],4),round(z['saving'],2),z['graph_count'],z['inference_count'])
    print(home)
SOURCE={
    "mem07": "6cc2f46a4e2a52aad80a3acb1791be95777b77488a020123412f4119d0371955",
    "late07": "ff9cd444e83e77d0230ecea732331cb54282609fdbe43bccaef274b01672cee6",
    "more09": "37b1de36d91685a27eefd83379e538f77da22e25c0fa7a68d90344eca2e32d46"
}

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('name')
    cli.add_argument('--panel',choices=['smoke','screen','captured07','captured09','fresh','archive03',*PAIRED])
    cli.add_argument('--parents',default=','.join(MAIN))
    cli.add_argument('--replicate',type=int,default=9)
    cli.add_argument('--methods',nargs='+',choices=list(arms()))
    cli.add_argument('--passes',type=int,choices=(1,2),default=1)
    cli.add_argument('--seed',type=int,default=122916)
    mode=cli.add_mutually_exclusive_group()
    mode.add_argument('--verify',action='store_true');mode.add_argument('--resume',action='store_true')
    a=cli.parse_args()
    guard()
    home=WORK/('historical' if a.panel=='archive03' else 'fixed')/checked(a.name)
    home.mkdir(parents=True,exist_ok=True)
    initial=home/'design.json'
    with f.exclusive(WORK),f.exclusive(home):
        if a.verify or a.resume:
            spec=f.read(initial)
            req((not a.panel or a.panel==spec['panel']) and (spec['panel']!='archive03' or a.panel=='archive03'),'run mode mismatch')
            expected=configuration(spec['panel'],list(spec['arms']))
            req(all(expected[k]==spec[k] for k in expected) and spec['runner']==f.sha(Path(__file__)),'different software')
        else:
            if a.methods is None:a.methods=list(frame(a.panel)['methods']) if a.panel in PAIRED else DEFAULT
            spec=dict(panel=a.panel or 'smoke',replicate=a.replicate,parents=a.parents.split(','),passes=a.passes,seed=a.seed,
                      runner=f.sha(Path(__file__)),**configuration(a.panel or 'smoke',a.methods))
            if a.panel=='archive03':
                spec.update(replicate=3,parents=sorted(p for p in SPLIT if SPLIT[p]=='test'))
                spec['frozen']=released(spec)
        f.publish(initial,f.encoded(spec),a.verify)
        execute(home,spec,a.verify)
