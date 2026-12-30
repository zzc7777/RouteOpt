"""Replay the 23-state ablation of arc scores in later column admission.

Only the admission ranking of a large verified exact batch is changed. No
changes to exact search, its witnesses, bounds, graph or initial supply.
"""
import argparse
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent/'core'))
import builder
import protocol as pr
import stages

f, check = pr.f, pr.req
BASE = pr.ROOT/'build/hp22-price'
EXE = BASE/'x/b/Release/dvrp_solve.exe'
RENAME = dict(L22X='Q12CX', L22N='Q12CN', Q12D='Q12CR', QF8D='Q12CR2')
SAMPLE = ('late07_r209_r07_28','more09_c207_r09_16')


def render():
    files = builder.render()
    s = files['selection.inc'].decode()
    for before, after in [
        ('bool enabled,rows,audit;', 'bool enabled,rows,audit,pricedOnly;'),
        ('enabled=!policy.empty();', 'enabled=!policy.empty();pricedOnly=policy=="rc";'),
        ('policy=="prob"&&', '(pricedOnly||policy=="prob")&&'),
        ('    ranks();', '    if(!pricedOnly)ranks();'),
        ('const double cost=loss(d,c.route);', 'const double cost=pricedOnly?0.:loss(d,c.route);'),
        ('priority.emplace_back(cost-std::log(-c.reducedCost),i);',
         'priority.emplace_back(pricedOnly?c.reducedCost:cost-std::log(-c.reducedCost),i);'),
    ]:
        check(s.count(before)==1,'selection code changed')
        s=s.replace(before,after)
    files['selection.inc']=s.encode()
    return files


def methods(source):
    result={}
    for m in source:
        new=RENAME.get(m,m)
        if m in RENAME:
            main=new.replace('Q12C','Q12')
            check(source[main]['HP_PACK22']=='prob','unexpected comparator')
            result[new]=dict(source[main],HP_PACK22='rc')
        else:
            result[new]=source[m]
    check(len(result)==10 and set(RENAME.values())<=set(result),'incomplete arms')
    return result


def replay(label,small,verify):
    check(BASE.resolve()==BASE,'unexpected location')
    hashes={n:f.digest(b) for n,b in render().items()}
    hashes['binary']=f.sha(EXE)
    check(hashes==f.read(BASE/'digests.json'),'run build first')
    # The original frame loader validates its digest, configurations and weights.
    frame=stages.frame('stress23')
    original={k:pr.arms()[k] for k in frame['methods']}
    arms=methods(original)
    pr.EXE=EXE
    home=pr.WORK/'price'/pr.checked(label)
    check(home.resolve()==home,'redirected experiment')
    pr.WORK.mkdir(exist_ok=True)
    with f.exclusive(pr.WORK):
        raw,order=stages.replay('stress23',list(original),verify)
        states={k:s for k,s in raw.items() if not small or k in SAMPLE}
        todo=[(k,RENAME.get(m,m)) for k,m in order if k in states]
        check(len(states)==(2 if small else 23) and len(todo)==len(states)*10,'case count')
        spec=dict(states=states,schedule=todo,arms=arms,frame=stages.REPLAY_SHA,binary=hashes['binary'],
                  script=f.sha(Path(__file__)),runtime=f.sha(EXE.with_name('cplex2210.dll')),
                  helpers=[f.sha(Path(t.__file__)) for t in (builder,pr,stages)],args=pr.PARAMS)
        f.publish(home/'plan.json',f.encoded(spec),verify)
        design=f.sha(home/'plan.json')
        records=[];answers={};accepted={}
        for k,m in todo:
            opt=arms[m]
            path,stage=pr.snapshot(k,states[k])
            folder=home/k/m
            if not verify and not (folder/'receipt.json').is_file():pr.available()
            base,rows,info=pr.trial(folder,[k,m],design,path,opt,'replay',verify)
            r,=rows
            score=f.inspect(r,stage,opt['HP_METHOD'],answers.setdefault(k,{}))
            check(info['code']==0 and int(r['fresh'])==1 and
                  r['status'] in ('Optimal','TimeLimit','ResourceLimit','NodeLimit','IterationLimit'),'unexpected exit')
            tag=k,m.replace('Q12C','Q12')
            check(accepted.setdefault(tag,r['addH'])==r['addH'],'different first supply')
            v=dict(block=k,arm=m,repeat=1,parent=states[k]['parent'],stage=int(r['stage']),input_sha=states[k]['sha'],
                   status=r['status'],score=score,outer=info['outer'],inference_count=r['inference_count'],
                   graph_count=r['graph_count'])
            for field in ('bp','copy','network20','lp','root','light_s','heavy_s','exact_s','nodes','it','simplex','lb','ub','addH'):
                v[field]=float(r[field])
            if 'HP_LINK22' in opt:
                trace,=f.rows(base/'actions.csv')
                v['packets']=int(trace['packets'])
            else:v['packets']=0
            records.append(v)
            if not verify and len(records)%10==0:print('Completed',len(records),'of',len(todo),flush=True)
        if small:
            check(all(v['packets']>0 for v in records if v['arm'] in RENAME.values()),'ranking not exercised')
        stats,parents=stages.summary(records,list(arms),1)
        for k,data in [('trials',records),('summary',stats),('parents',parents),
                       ('effects',stages.contrasts(records,list(arms),1))]:
            f.publish(home/(k+'.csv'),f.table(data),verify)
        print('Verified',len(records),'at',home)


if __name__=='__main__':
    arg=argparse.ArgumentParser()
    arg.add_argument('mode',choices=('build','smoke','run'))
    arg.add_argument('--verify',action='store_true')
    arg.add_argument('--name')
    opt=arg.parse_args()
    if opt.mode=='build':
        check(not opt.verify and not opt.name,'build has no trial parameters')
        pr.available()
        builder.BASE=BASE
        builder.build(render(),2)
    else:
        replay(opt.name or opt.mode,opt.mode=='smoke',opt.verify)
