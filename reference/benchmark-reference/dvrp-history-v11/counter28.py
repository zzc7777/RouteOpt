"""Counterfactual control on the already audited r12 days.

Only *cold* solves. Reconstruct exactly the physical inputs encountered on two
different days. Never read a candidate route, cost bound or undisclosed customer
into the pricing problem. Day routes and duals are not needed to solve cold.
"""
from common28 import HERE, OUT, f, pr, req, storage, Path
from day28 import NAMES, config
from matched28 import REFERENCE as FLOW, EVIDENCE
import audit20
import argparse
import json
from collections import defaultdict

SAME=OUT/'runs/same12'
ORIGINS=('A','mix')
FIXED={'plan.json':'646880736ddc24ca64b1fc2598b089ff1002b1d65c08cadca493131568bb43c8',
       'trials.csv':'4359abfac3d975201ffe68bb8ddcbe9fbc8f975050583342edc056152eb10417'}
HOME=storage('runs','counter12')


def line(*fields):
    return ' '.join(format(x,'.17g') if isinstance(x,float) else str(x) for x in fields)+'\n'


def physical(log,i,starts,points,times):
    stage=log['STAGE'][i]
    ids=json.loads(stage['customers'])
    prev=json.loads(log['STAGE'][i-1]['customers'])
    req(int(stage['id'])==i and len(set(ids)-set(prev))==1 and
        all(points[k][-1]<=times[i] for k in ids) and
        all(points[k][-1]<=times[i-1] for k in prev),'wrong event')
    dep=tuple(float(stage[t]) for t in ('return_x','return_y','return_deadline'))
    t,fixed=float(stage['time']),float(stage['fixed_cost'])
    req(t==times[i] and dep==(*points[0][:2],points[0][4]),'event or depot')
    cust={k:points[k][:6] for k in ids}
    v,origins={},{}
    for s in starts[i]:
        k=int(s['key'])
        origins[k]=int(s['customer'])
        v[k]=tuple(float(s[j]) for j in ('x','y','time','remaining_capacity'))
    req(list(v)[0]==0 and len(v)==int(stage['external_starts'])+1 and len(cust)==len(ids),'bad starts')
    digest=f.digest(f.encoded([i,sorted(cust),[(k,origins[k],*[round(x,7) for x in v[k]])
                                               for k in sorted(v)]]))
    raw=line(i,t,fixed,*dep,len(cust),len(v)-1,0,0,0,len(prev),times[i-1],-1)
    raw+=''.join(line(k,*row)for k,row in cust.items())
    raw+=''.join(line(k,origins[k],*row)for k,row in v.items())
    raw+=line(*prev)
    return raw.encode('ascii'), (i,t,fixed,cust,v,dep),digest


def inputs(plan,fixed):
    allrows={(r['parent'],r['arm'],int(r['stage'])):r for r in f.rows(FLOW/'events.csv')}
    panels={}
    for mother in NAMES:
        case=plan['cases'][mother]
        cap,points,times=f.instance(Path(case['file']))
        for origin in ORIGINS:
            job=FLOW/'p1'/mother/origin
            flags=plan['arms'][origin]
            place,stages,o=pr.trial(job,[1,mother,origin],EVIDENCE['plan.json'],
                                    Path(case['file']),flags,'day',True)
            rec,verified=audit20.verify(place,case,origin,flags,45,o['outer'],o['code'],base=True)
            req(rec['complete'] and len(stages)==101,'incomplete source')
            log=audit20.parse(place/'log.txt')
            starts=defaultdict(list)
            for row in log['START']:
                starts[int(row['stage'])].append(row)
            for i in range(1,101):
                raw,state,key=physical(log,i,starts,points,times)
                row=allrows[mother,origin,i]
                req(key==verified[i][0]==row['state_signature'] and state[4][0][3]==cap and
                    all(row[j]==stages[i][j] for j in ('status','ub','signature','bp','copy','t')),
                    'different day or physical state')
                block=f'{mother}_r12_{i}'
                if origin=='A':
                    old,prior=pr.snapshot(block,fixed['states'][block])
                    req(state==prior,'A input disagreement '+block)
                    lines=old.read_text('ascii').splitlines()
                    # Solver search also depends on order, not just customer sets.
                    n=1+len(state[3])+len(state[4])
                    def numeric(seq):
                        return [list(map(float,s.split())) for s in seq[1:n]]
                    req(numeric(lines)==numeric(raw.decode().splitlines()),'input sequence '+block)
                panels[block,origin]=(raw,state,row)
    req(len(panels)==600,'missing stage')
    return panels


def compose(verify):
    flags,signature=config()
    req(all(f.sha(h/k)==v for h,z in ((FLOW,EVIDENCE),(SAME,FIXED))for k,v in z.items()),'source changed')
    fixed,plan=(f.read(h/'plan.json')for h in (SAME,FLOW))
    req(plan['cases']==pr.case_list(list(NAMES),12) and plan['arms']==flags and
        fixed['arms']['A']=={'HP_METHOD':'cold','HP_ARM10':'A'},'different day or cold method')
    panels=inputs(plan,fixed)
    groups=[]
    for j,(_,blocks,_) in enumerate(fixed['schedule']):
        keys=[(k,m)for t,k in enumerate(blocks)for m in (ORIGINS if (j+t)%2==0 else ORIGINS[::-1])]
        groups.append(keys)
    req(len(groups)==25 and sorted(k for group in groups for k in group)==sorted(panels),'not paired')
    hashes=signature()
    for p in (Path(__file__),Path(audit20.__file__),HERE/'matched28.py'):
        hashes[str(p.resolve())]=f.sha(p)
    spec=dict(schedule=groups,hashes=hashes,development_only=True,limit=45,source=EVIDENCE,control=FIXED,
              flags=fixed['arms']['A'],inputs={k+'_'+m:f.digest(v[0]) for (k,m),v in panels.items()})
    for j,group in enumerate(groups):
        f.publish(HOME/'packs'/f'{j}.dat',b''.join(panels[k][0] for k in group),verify)
    f.publish(HOME/'plan.json',f.encoded(spec),verify)
    print('Audited 600 inputs. All 300 A controls match archived physical state and order.',flush=True)
    return spec,panels


def run(verify,plan_only):
    spec,panels=compose(verify)
    if plan_only:return
    sig=f.sha(HOME/'plan.json')
    rows=[]
    for j,group in enumerate(spec['schedule']):
        job=HOME/'p1'/f'b{j}'/'cold'
        if not verify and not (job/'receipt.json').exists():pr.available()
        flags=dict(spec['flags'],HP_PACK25=str(len(group)))
        folder,stages,o=pr.trial(job,[1,j,'cold'],sig,HOME/'packs'/f'{j}.dat',flags,'replay',verify)
        req(o['code']==0 and not (folder/'edits25.csv').exists(),'unexpected algorithm')
        for (block,origin),z in zip(group,stages,strict=True):
            raw,state,day=panels[block,origin]
            score=f.inspect(z,state,'cold',{})
            req(z['chosen']=='cold' and int(z['fresh'])==1 and
                all(int(z[k])==0 for k in ('oldpool','addH','addD','attempts')),'history used')
            if z['status']=='Optimal':
                f.close(z['ub'],day['ub'])
                f.close(z['total'],day['total'])
            same_work=all(z[k]==day[k] for k in ('signature','root_it','nodes','exact'))
            rows.append(dict(block=block,origin=origin,parent=day['parent'],stage=day['stage'],
                status=z['status'],state_sha=day['state_signature'],cold_s=score,
                own_s=float(day['bp'])+float(day['copy']),same_work=int(same_work),
                **{l:z[l]for l in ('root_it','nodes','exact','lp','light_s','heavy_s','exact_s','simplex')},
                **{'own_'+l:day[l]for l in ('root_it','nodes','exact','simplex')}))
        if not verify:print(j+1,'/',len(spec['schedule']),flush=True)
    f.publish(HOME/'pairs.csv',f.table(rows),verify)
    q=[r for r in rows if r['origin']=='A']
    print('A-control mismatched signature or root, nodes, exact',sum(1-r['same_work']for r in q))
    req(len(rows)==600 and len(q)==300 and all(r['same_work']for r in q),'unstable control')
    for p in ('all',*NAMES):
        for m in ORIGINS:
            q=[r for r in rows if r['origin']==m and p in ('all',r['parent'])]
            cost=lambda k:sum(float(t[k])for t in q)
            print(p,m,'cold,own,old/new nodes & exact,optimal',
                  *(round(cost(k),6)for k in ('cold_s','own_s','nodes','own_nodes','exact','own_exact')),
                  sum(t['status']=='Optimal'for t in q))
    req(all(f.sha(Path(p))==v for p,v in spec['hashes'].items()),'changed during audit')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    mutually=parser.add_mutually_exclusive_group()
    mutually.add_argument('--verify',action='store_true')
    mutually.add_argument('--plan',action='store_true')
    args=parser.parse_args()
    HOME.mkdir(parents=True,exist_ok=True)
    with f.exclusive(OUT),f.exclusive(HOME):
        run(args.verify,args.plan)
