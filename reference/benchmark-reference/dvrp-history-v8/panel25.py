"""Additional, equally spaced validation snapshots from real cold days.

days are collected without using any of the candidate policies. The cohort
and order are fixed before capture. Unreached requests are counted explicitly.
"""
from build25 import pr,f,OUT,HERE,EXE,guard
from run25 import archive,flags,fingerprint,fixed
from pathlib import Path
import argparse,collections,json
req=pr.req
RECORD=dict(HP_METHOD='record',HP_ARM10='A')

def cases(parents,rep):
    selected=pr.case_list(parents,rep)
    for k,t in selected.items():
        t.update(case=k,known_layout=True)
    return selected

def capture(home,spec,verify):
    tag=f.sha(home/'capture.json')
    states={};days=[];order=[];answers={}
    for name,t in spec['cases'].items():
        dest=home/'source'/name
        p=Path(t['file'])
        req(pr.SPLIT[name]=='val' and f.sha(p)==t['sha'],'dev only')
        if not verify and not (dest/'receipt.json').exists():pr.available()
        folder,zs,rec=pr.trial(dest,[name,t['sha']],tag,p,RECORD,'record',verify)
        req(zs and not (folder/'edits25.csv').exists() and all(z['chosen']=='cold'and not int(z['addH'])for z in zs),'record')
        day,items,truth=f.recorded(t,folder)
        days.append(day)
        frame=[]
        for state,raw,fresh in items:
            i=state[0];req(fresh==1 and i>0,'single arrival')
            key=f"s_{home.name}_{name}_{i}"
            req(key not in states,'duplicate capture')
            f.publish(OUT/'inputs'/(key+'.dat'),raw,verify)
            item=dict(parent=name,stage=i,sha=f.digest(raw),split='val')
            states[key]=item
            pr.snapshot(key,item)
            frame.append(key)
            if i in truth:answers[key]=truth[i]
        order.append(frame)
        print(name,len(items),'of',t['planned'],day['end'],flush=True)
    f.publish(home/'days.csv',f.table(days),verify)
    f.publish(home/'states.json',f.encoded(dict(states=states,order=order)),verify)
    f.publish(home/'verified_bounds.json',f.encoded(answers),verify)
    return days

def panel(home,count):
    doc=f.read(home/'states.json');names=doc['order'];frames=[]
    for keys in names:
        n=len(keys)
        frames.append([keys[(2*i+1)*n//(2*count)]for i in range(count)] if 0<count<n else keys)
    states={}
    for j in range(max(map(len,frames))):
        for i in range(len(frames)):
            frm=frames[(i+j)%len(frames)]
            if j<len(frm):
                k=frm[j]
                states[k]=doc['states'][k]
    req(len(states)==sum(map(len,frames))>0,'incomplete panel')
    return states

def controls(home,a):
    m=a.methods
    req(a.count>=0 and m[0]=='A'and len(set(m))==len(m)>=2 and 1<=a.pack<=40,'methods or budget')
    arms={k:flags(k)for k in m}
    hashes=fingerprint(arms);hashes[str(Path(__file__).resolve())]=f.sha(Path(__file__))
    states=panel(home,a.count);keys=list(states)
    tasks=[]
    for i in range(0,len(keys),a.pack):
        j=(i//a.pack)%len(m)
        tasks.append([1,keys[i:i+a.pack],m[j:]+m[:j]])
    if a.passes==2:tasks+=[[2,b[::-1],t[::-1]]for p,b,t in tasks[::-1]]
    return dict(kind='validation',trace=False,arms=arms,states=states,hashes=hashes,
                schedule=tasks,passes=a.passes,cohort=home.name,capture=f.sha(home/'capture.json'),
                source=f.sha(home/'states.json'),count=a.count)

def main():
    cli=argparse.ArgumentParser()
    cli.add_argument('action',choices=['capture','check','run','verify'])
    cli.add_argument('panel')
    cli.add_argument('--rep',type=int,default=18)
    cli.add_argument('--parents',nargs='+',default=list(pr.MAIN+pr.EXT))
    cli.add_argument('--name')
    cli.add_argument('--count',type=int,default=12)
    cli.add_argument('--pack',type=int,default=8)
    cli.add_argument('--passes',type=int,choices=[1,2],default=2)
    cli.add_argument('--methods',nargs='+',default=['A','R3b4p4','N3b4p4_path1'])
    a=cli.parse_args()
    home=OUT/'cohorts'/pr.checked(a.panel)
    req(home.resolve()==home,'redirected path')
    verify=a.action in ('check','verify')
    guard(not verify)
    with f.exclusive(OUT):
        if a.action=='capture':
            home.mkdir(exist_ok=True,parents=True)
            spec=dict(cases=cases(a.parents,a.rep),environment=RECORD,rep=a.rep,
                      executable=f.sha(EXE),dll=f.sha(EXE.with_name('cplex2210.dll')),code=f.sha(Path(__file__)))
            f.publish(home/'capture.json',f.encoded(spec))
            capture(home,spec,False)
            return
        locked=f.read(home/'capture.json')
        req(locked['cases']==cases(list(locked['cases']),locked['rep']) and locked['environment']==RECORD,
            'changed development split')
        capture(home,locked,True)
        if a.action=='check':return
        req(a.name,'use --name')
        dest=OUT/'runs'/pr.checked(a.name)
        req(dest.resolve()==dest,'redirected result')
        plan=controls(home,a)
        if verify:
            old=f.read(dest/'plan.json')
            # Verify the archived policy, timings and raw records, never execute old code.
            for k in ('kind','cohort','source','capture','states','schedule','passes'):
                req(plan[k]==old[k],'changed '+k)
            plan=old
        archive(plan['hashes'],verify)
        f.publish(dest/'plan.json',f.encoded(plan),verify)
        fixed(dest,plan,verify)
        bounds=f.read(home/'verified_bounds.json')
        for row in f.rows(dest/'trials.csv'):
            if row['block']in bounds and row['status']=='Optimal':f.close(row['ub'],bounds[row['block']])
        print('Compared with independently recorded optima.')
if __name__=='__main__':main()
