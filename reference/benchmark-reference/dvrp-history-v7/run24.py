"""Paired root-repair experiments. Fresh executions on development only."""
from build24 import OUT,BASE,EXE,pr,f,HERE,guard
import argparse,collections,json,os,random,re,sys,math,time
from pathlib import Path
from test_repair import check_plans
from trace_checks import check_accounting
import day as days

req=pr.req
NIGHT=pr.ROOT/'build/hp22-night'
LOG_HASH='0e163b5993962ac83aa8a0257897cc973a70b110ed2eec889c599ccd734fcc3c'

def flags(arm,model,trace=False,day=False,dual=None,useful=None):
    if arm=='A':r={'HP_METHOD':'cold','HP_ARM10':'A'}
    else:
        changes=arm.startswith('C')
        if changes:arm=arm[1:]
        paired=arm.startswith('P')
        if paired:arm=arm[1:]
        initial=arm.startswith('S')
        if initial:arm=arm[1:]
        req(re.fullmatch('[IRNDU][1-9][0-9]{0,2}',arm) and 1<=int(arm[1:])<=256,'arm')
        kind={'I':'insert','R':'rule','N':'learn','D':'learn','U':'learn'}[arm[0]]
        if arm[0]=='U':req(paired and changes,'useful target requires changed-only paired repair')
        r=dict(HP_METHOD='record',HP_ARM10='A',HP_REPAIR24=kind,HP_WIDTH24=arm[1:])
        if paired:
            req(not initial and kind!='insert','unsupported pair mode')
            r['HP_PAIR24']='1'
        if changes:
            req(not initial,'cannot initialize from an incomplete cover')
            r['HP_CHANGE24']='1'
        if initial:r['HP_INIT24']='1'
        if kind=='learn':r['HP_MODEL24']=str({'D':dual,'N':model,'U':useful}[arm[0]])
        if trace:r['HP_TRACE24']='1'
    if day:r['HP_DAY20']='1'
    return r

def panel(rep,count,trace,verify):
    csv=NIGHT/'trials.csv'
    req(f.sha(csv)==LOG_HASH,'changed archive index')
    # Only the reached stage indices and their hashes are used. The scheduler never inspects times or solutions.
    meta={t['block']:dict(parent=t['parent'],stage=int(t['stage']),sha=t['input_sha'],split='val')
          for t in f.rows(csv) if t['arm']=='A' and int(t['rep'])==rep}
    if trace:
        req(rep==16,'diagnostic uses r16')
        order=['rc107_r16_55','r109_r16_30','c107_r16_1','c207_r16_25','r209_r16_40','rc207_r16_18']
    else:
        frames=[]
        for p in pr.MAIN:
            names=sorted([k for k,t in meta.items()if t['parent']==p],key=lambda k:meta[k]['stage'])
            req([meta[k]['stage']for k in names]==list(range(1,len(names)+1)),'noncontiguous history')
            req(len(names)>=count,'too few observations')
            frames.append(names if count==0 else [names[(2*j+1)*len(names)//(2*count)] for j in range(count)])
        order=[]
        for j in range(max(map(len,frames))):
            for i in range(len(frames)):
                group=frames[(i+j)%len(frames)]
                if j<len(group):order.append(group[j])
    states={}
    for k in order:
        r=meta[k]
        req(pr.SPLIT[r['parent']]=='val' and k==f"{r['parent']}_r{rep:02d}_{r['stage']}",'parent or key')
        raw=(NIGHT/'inputs'/(k+'.dat')).read_bytes()
        req(f.digest(raw)==r['sha'],'input changed')
        f.publish(OUT/'inputs'/(k+'.dat'),raw,verify)
        pr.snapshot(k,r)
        states[k]=r
    req(len(states)==len(order)>0,'duplicate stages')
    return states

def method_check(folder,flags,zs):
    req(not (folder/'actions.csv').exists(),'old graph activated')
    trace=flags.get('HP_TRACE24')=='1'
    mode=flags.get('HP_REPAIR24')
    path=folder/'repair.csv'
    req(bool(mode)==path.exists(),'repair mode')
    data=f.rows(path) if mode else [None]*len(zs)
    req(len(data)==len(zs),'repair row count')
    for z,row in zip(zs,data,strict=True):
        req(all(float(z[k])==0 for k in ('actions20','network20','early20','later20','touched','addD','alt_added')),'another learned component active')
        if row:
            req(row['stage']==z['stage'] and row['mode']==mode and row['width']==flags['HP_WIDTH24'],'method identity')
            req(0<=int(row['calls'])<=1 and 0<=int(row['plans'])<=int(row['width']),'edit budget')
            req(0<=int(row['accepted'])<=int(row['unique']) and row['accepted']==z['addH'],'column accounting')
            req(int(row['moved'])<=int(row['plans']),'transfer count')
            req(row.get('pair','0')==flags.get('HP_PAIR24','0'),'repair kind')
            req(row.get('changes','0')==flags.get('HP_CHANGE24','0'),'edit scope')
            if flags.get('HP_CHANGE24'):
                req(int(row['unique'])<=2*int(row['plans']),'unmodified routes admitted')
            if flags.get('HP_INIT24') and row['accepted']!='0':
                req(row['unique']==row['accepted']==z['init_cols'],'complete initial union')
            if mode=='insert':req(int(row['moved'])==0 and int(row['second'])==0,'unexpected transfer')
            if int(z['stage'])==0:req(not int(row['calls']),'initial stage')
            if mode=='learn' and int(row['first']):req(int(row['net'])>0,'missing neural call')
            elif mode!='learn':req(float(row['infer'])==0 and not int(row['net']),'model in control')
        else:req(float(z['addH'])==0 and int(z['oldpool'])==0,'cold contamination')
    req(trace==(folder/'edits.csv').exists(),'trace switch')
    return data

def summarize(records,methods):
    n=len(records)//len(methods)
    req(n*len(methods)==len(records) and n>0,'incomplete')
    data=collections.defaultdict(dict)
    for r in records:
        group=data[(r['pass_id'],r['block'])]
        req(r['arm'] not in group,'duplicate')
        group[r['arm']]=r
    req(all(set(g)==set(methods) for g in data.values()),'unpaired')
    out={}
    for arm in methods:
        cur=[g[arm] for g in data.values()]
        vals={k:math.fsum(float(t[k]) for t in cur) for k in
              ('score','lp','root','light_s','heavy_s','exact_s','it','nodes','addH','build','offer','infer','plans','moved','calls','fallback')}
        vals.update(count=n,optimal=sum(t['status']=='Optimal' for t in cur),
                    lost=sum(g['A']['status']=='Optimal' and g[arm]['status']!='Optimal' for g in data.values()),
                    gained=sum(g['A']['status']!='Optimal' and g[arm]['status']=='Optimal' for g in data.values()))
        vals['saving']=100*(1-vals['score']/(out['A']['score'] if arm!='A' else vals['score']))
        out[arm]=vals
    return out

def fixed(home,spec,verify):
    results=[];refs=collections.defaultdict(dict)
    sig=f.sha(home/'plan.json')
    for i,(repeat,k,order) in enumerate(spec['schedule']):
        item=spec['states'][k]
        path,state=pr.snapshot(k,item)
        current=[]
        for m in order:
            arm=spec['arms'][m]
            temp=home/f'p{repeat}'/k/m
            if not verify and not (temp/'receipt.json').is_file():pr.available()
            folder,zs,rc=pr.trial(temp,[repeat,k,m],sig,path,arm,'replay',verify)
            z,=zs
            v=f.inspect(z,state,arm['HP_METHOD'],refs[k])
            a,=method_check(folder,arm,zs)
            if a and spec['trace']:
                check_plans(path,folder)
                check_accounting(path,folder,arm)
            rec=dict(pass_id=repeat,block=k,parent=item['parent'],arm=m,stage=z['stage'],status=z['status'],
                     input_sha=item['sha'],score=v,outer=rc['outer'])
            rec.update({h:z[h]for h in ('lb','ub','bp','copy','lp','root','light_s','heavy_s','exact_s',
                                         'it','nodes','addH','build','offer','ng_changes','exact','root_it','first_exact')})
            rec.update({h:a[h] if a else 0 for h in ('calls','plans','moved','net','infer','unique','best','first','second','fallback')})
            current.append(rec)
        results+=current
        if not verify:
            pr.write(home/'progress.csv',f.table(results))
            if (i+1)%6==0 or i==0 or i==len(spec['schedule'])-1:
                print(i+1,'/',len(spec['schedule']),k,'sums',
                      {m:round(v['score'],3)for m,v in summarize(results,list(spec['arms'])).items()},flush=True)
    totals=summarize(results,list(spec['arms']))
    for name,raw in [('trials.csv',f.table(results)),('summary.json',f.encoded(totals))]:
        f.publish(home/name,raw,verify)
    print('Audit' if spec['trace'] else 'Paired development',home.name,len(results),'runs')
    for m,z in totals.items():
        print(m,'optimal',z['optimal'],'seconds',round(z['score'],4),'saving',round(z['saving'],2),
              'columns',z['addH'],'transfers',z['moved'],'fallback',z['fallback'],flush=True)

def continuous(home,spec,verify):
    sig=f.sha(home/'plan.json')
    data=[];events=[];answers={};initial={}
    for p,k,order in spec['schedule']:
        case=spec['cases'][k]
        path=Path(case['file']);req(f.sha(path)==case['sha'] and pr.SPLIT[k]=='val','event input')
        for m in order:
            arm=spec['arms'][m];d=home/f'p{p}'/k/m
            if not verify and not (d/'receipt.json').is_file():pr.available()
            folder,zs,o=pr.trial(d,[p,k,m],sig,path,arm,'day',verify)
            rows=method_check(folder,arm,zs)
            result,states=days.verify(folder,case,m,arm,o['outer'],o['code'],zs)
            result.update(net_s=sum(float(t['infer'])for t in rows if t),
                          net_calls=sum(int(t['net'])for t in rows if t))
            data.append(dict(pass_id=p,rep=case['replicate'],**result))
            for j,(key,r) in enumerate(states):
                if j==0:req(initial.setdefault(k,key)==key,'initial mismatch')
                if r['status']=='Optimal':f.close(r['ub'],answers.setdefault((k,key),r['ub']))
                events.append(dict(pass_id=p,rep=case['replicate'],parent=k,arm=m,state_signature=key,**r))
            if not verify:
                pr.write(home/'progress.csv',f.table(data))
                print(k,m,result['status'],result['reached'],round(result['dyn_s'],3),'s',flush=True)
    totals=days.summarize_days(data,spec)
    for name,raw in [('days.csv',f.table(data)),('events.csv',f.table(events)),('summary.json',f.encoded(totals))]:
        f.publish(home/name,raw,verify)
    print('Autonomous development days')
    for m,t in totals.items():print(m,'complete',t['complete'],'dynamic',t['dyn_s'],'saving',t.get('saving_dyn_s'))

def main():
    cli=argparse.ArgumentParser()
    cli.add_argument('name')
    cli.add_argument('--kind',choices=['trace','fixed','day'],default='fixed')
    cli.add_argument('--rep',type=int,default=16)
    cli.add_argument('--count',type=int,default=6,help='stratified inputs per parent, 0 selects all reached')
    cli.add_argument('--methods',nargs='+',default=['A','I12','R12','N12'])
    cli.add_argument('--passes',type=int,choices=(1,2),default=1)
    cli.add_argument('--model',default='edit1')
    cli.add_argument('--dual',default='dual1')
    cli.add_argument('--useful',default='useful1')
    cli.add_argument('--parents',nargs='+',default=list(pr.MAIN))
    cli.add_argument('--verify',action='store_true')
    args=cli.parse_args()
    guard()
    home=OUT/'runs'/pr.checked(args.name)
    req(home.resolve()==home,'run folder redirected')
    home.mkdir(exist_ok=True,parents=True)
    trace=args.kind=='trace'
    full=args.kind=='day'
    def resolve_model(name):
        pr.checked(name)
        packaged=HERE/'models'/name/'policy.txt'
        return packaged if packaged.exists() else OUT/'training'/name/'policy.txt'
    model=resolve_model(args.model)
    req(f.sha(model)==f.read(model.parent/'fit.json')['model'],'model changed')
    req(args.count>=0 and args.methods[0]=='A' and len(set(args.methods))==len(args.methods)>=2,'methods')
    dual=resolve_model(args.dual)
    using_dual=any(m.lstrip('CSP').startswith('D') for m in args.methods)
    if using_dual:
        signature=f.read(dual.parent/'fit.json')
        req(signature['target']=='dual' and signature['model']==f.sha(dual),'dual label model')
    useful=resolve_model(args.useful)
    using_useful=any(m.lstrip('CSP').startswith('U') for m in args.methods)
    if using_useful:
        signature=f.read(useful.parent/'fit.json')
        req(signature['target']=='useful' and signature['model']==f.sha(useful),'useful label model')
    lib={m:flags(m,model,trace,full,dual,useful)for m in args.methods}
    spec=dict(kind=args.kind,trace=trace,arms=lib,rep=args.rep,passes=args.passes,
              hashes={str(p):f.sha(p) for p in [EXE,EXE.with_name('cplex2210.dll'),model,BASE/'digests.json',
                       HERE/'run24.py',HERE/'test_repair.py',HERE/'trace_checks.py',HERE/'build24.py',Path(pr.__file__),Path(f.__file__),
                       Path(days.__file__),Path(days.audit20.__file__)]})
    for controls in lib.values():
        if 'HP_MODEL24' in controls:
            is_pair=f.read(Path(controls['HP_MODEL24']).parent/'fit.json').get('paired',False)
            req(is_pair==(controls.get('HP_PAIR24')=='1'),'wrong model family')
    if using_dual:spec['hashes'][str(dual)]=f.sha(dual)
    if using_useful:spec['hashes'][str(useful)]=f.sha(useful)
    with f.exclusive(OUT),f.exclusive(home):
        if full:
            spec['cases']=pr.case_list(args.parents,args.rep)
            keys=list(args.parents)
        else:
            req(12<=args.rep<=16 and args.parents==list(pr.MAIN),'six-parent developer archive')
            spec['states']=panel(args.rep,args.count,trace,args.verify)
            keys=list(spec['states'])
        schedule=[]
        arms=list(lib)
        for j,k in enumerate(keys):
            i=(j+j//len(pr.MAIN))%len(arms)
            schedule.append([1,k,arms[i:]+arms[:i]])
        if args.passes==2:schedule+=[[2,k,order[::-1]] for p,k,order in schedule[::-1]]
        spec['schedule']=schedule
        f.publish(home/'plan.json',f.encoded(spec),args.verify)
        print(home,'groups',len(schedule),'methods',list(lib),flush=True)
        (continuous if full else fixed)(home,spec,args.verify)
if __name__=='__main__':main()
