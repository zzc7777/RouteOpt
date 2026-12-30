"""One offline experiment on fitting parents. Do not use this executable for comparisons.

Run "python -B first_batch.py build", then "python -B first_batch.py run" and
"python -B first_batch.py verify". Q12N is fixed before and after one action.
At the first eligible verified batch, change only the ranking within a fixed quota.
The complete pricing engine, bound, witnesses and stopping condition do not change.
"""
from pathlib import Path
import argparse, collections, json, math, random, sys, zipfile
sys.path.insert(0, str(Path(__file__).resolve().parent/'core'))
import builder
import protocol as pr

f, check = pr.f, pr.req
HOME = pr.ROOT/'build/hp22-first'
DATA = pr.ROOT/'output/history-memory-22/first.zip'
PACK = 'eba65a478dcc55e9e7f22de0d7c8cd226147b359f6914221d1117d2ef4baedd8'
METHODS = ['N', 'R', 'C']  # same history network everywhere else; C ranks by negative reduced cost
EXE = HOME/'x/b/Release/dvrp_solve.exe'


def render():
    sources = builder.render()
    def replace(file, a, b):
        text = sources[file].decode()
        check(text.count(a) == 1, a)
        sources[file] = text.replace(a, b).encode()
    # Store the ordinary rule score on exactly the same arcs as the GAT.
    replace('graph.inc', 'std::vector<double> scores;', 'std::vector<double> scores,prior;')
    replace('graph.inc', 'g.outgoing.resize(N);', 'g.outgoing.resize(N);g.prior=g.scores;')
    replace('graph.inc', 'g.edges.push_back({u,v,rule});',
            'g.edges.push_back({u,v,rule});g.prior[u*L+v]=rule;')
    sel = 'selection.inc'
    def switch(a,b):replace(sel,a,b)
    switch('std::vector<double> loss;', 'std::vector<double> loss,prior;')
    src = sources[sel].decode()
    old = src[src.index('void ranks()'):src.index('void select(')]
    new = old.replace('void ranks(){','void ranks(bool rule=false){\n    auto& weights=rule?status.prior:status.loss;')
    new = new.replace('const StageRoute& r){','const StageRoute& r,bool rule=false){\n    const auto& weights=rule?status.prior:status.loss;')
    new = new.replace('status.loss.', 'weights.').replace('status.loss[', 'weights[')
    new = new.replace('g.scores', 'scores').replace('const auto& g=Arc22::data;\n    std::vector',
          'const auto& g=Arc22::data;\n    const auto& scores=rule?g.prior:g.scores;\n    std::vector')
    new = new.replace('const bool network=Arc22::mode=="net";','const bool network=!rule;')
    switch(old,new)
    switch('    ranks();', '''    ranks();
    const bool first=!status.batches;
    const std::string policy=option("HP_FIRST22");
    ensure(w.replay&&Arc22::mode=="net"&&(policy=="N"||policy=="R"||policy=="C"),"diagnostic only");
    if(first)ranks(true);''')
    switch('priority.emplace_back(cost-std::log(-c.reducedCost),i);',
           '''const double fallback=first?loss(d,c.route,true):cost;
        const double chosen=(!first||policy=="N")?cost:(policy=="R"?fallback:0.);
        priority.emplace_back(chosen-std::log(-c.reducedCost),i);''')
    switch('    if(audit){\n        checks<<"B "',r'''    if(first){
        std::ofstream rec;
        rec.exceptions(std::ios::badbit|std::ios::failbit);
        rec.open("first.txt");
        rec<<std::setprecision(17)<<batch.size()<<' '<<size<<' '<<cap<<' '<<repricing<<'\n';
        for(size_t i=0;i<batch.size();++i){
            const auto& c=batch[i];
            rec<<int(take[i])<<' '<<int(best.at(c.route.startKey)==i)<<' '<<c.reducedCost
               <<' '<<loss(d,c.route)<<' '<<loss(d,c.route,true)<<' '<<c.route.startKey;
            for(int v:c.route.customerSequence)rec<<' '<<v;
            rec<<'\n';
        }
    }
    if(audit){
        checks<<"B "''')
    return sources


def training(verify):
    check(f.sha(DATA)==PACK,'changed fitting frame')
    with zipfile.ZipFile(DATA) as z:
        items=json.loads(z.read('frame.json'))
        check(len(items)==len({r['key'] for r in items})==326, 'bad frame')
        best={}
        for r in items:
            p=r['parent']
            check(pr.SPLIT[p]=='train' and r['key'].startswith(p+'_') and r['stage']>0, 'wrong split')
            if r['status']=='Optimal' and r['bp']<=1.5:
                best[p]=max(best.get(p,(-1,'')),(r['columns'],r['key']))
        keep={name for _,name in best.values()}
        check(len(best)==len(keep)==17 and {v+'.dat' for v in keep}|{'frame.json'}==set(z.namelist()),'parents')
        selected={}
        for r in items:
            k=pr.checked(r['key'])
            if k not in keep:continue
            raw=z.read(k+'.dat')
            check(f.digest(raw)==r['sha'] and raw.splitlines()[0].split()[-1]==b'-1','bad input')
            f.publish(pr.WORK/'inputs'/(k+'.dat'),raw,verify)
            selected[k]=dict(parent=r['parent'],sha=r['sha'],stage=r['stage'],split='train')
    return selected


def inspect(path,m,act,n):
    if not int(act['packets']):
        check(not path.exists(),'unexpected decision')
        return dict(digest='',candidates=0,held=0,forced=0,reprice=0),set()
    lines=path.read_text(encoding='ascii').splitlines()
    count,held,cap,reprice=map(int,lines[0].split())
    check(count==len(lines)-1 and count>cap==max(16,2*n),'first quota')
    best={};forced={};priority=[];taken=set()
    for i,v in enumerate(lines[1:]):
        take,witness,rc,net,rule,start,*_=v.split()
        check(take in ('0','1') and witness in ('0','1'),'flags')
        rc=float(rc)
        check(rc<0 and all(math.isfinite(float(x)) for x in (rc,net,rule)),'invalid negative')
        best[start]=min(best.get(start,math.inf),rc)
        if take=='1':taken.add(i)
        if witness=='1':
            check(start not in forced and take=='1','minimum per start')
            forced[start]=(rc,i)
        penalty={'N':float(net),'R':float(rule),'C':0.}[m]
        priority.append((penalty-math.log(-rc),i))
    check(best=={k:v for k,(v,i) in forced.items()},'minimum witness missing')
    expected={i for v,i in forced.values()}
    for v,i in sorted(priority):
        if len(expected)>=cap:break
        expected.add(i)
    check(expected==taken and held==len(taken)==max(cap,len(best)),'wrong batch')
    # Includes all ordered routes, their prices, both scores, and forced witnesses.
    digest=f.digest(('\n'.join([lines[0]]+[s[2:] for s in lines[1:]])).encode())
    return dict(digest=digest,candidates=count,held=held,forced=len(best),reprice=reprice),taken


def experiment(verify, label):
    # Dedicated process and build directory. No edits to the released solver.
    src=render()
    expected={k:f.digest(v) for k,v in src.items()}
    expected['binary']=f.sha(EXE)
    check(expected==f.read(HOME/'digests.json'),'build first')
    check(f.sha(pr.HERE/'models/activity.txt')==pr.WEIGHTS['activity'],'changed learner')
    check(f.digest((pr.V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n'))==
          f.read(pr.V1/'protocol.json')['sha256_lf']['parents.csv'],'changed split')
    pr.EXE=EXE
    pr.WORK=HOME/'records'
    pr.WORK.mkdir(exist_ok=True)
    place=pr.WORK/pr.checked(label)
    check(place.resolve()==place,'redirected trial')
    profiles={k:dict(pr.arms()['Q12N'],HP_FIRST22=k) for k in METHODS}
    with f.exclusive(pr.WORK):
        states=training(verify)
        seq=pr.cycle(states,METHODS,122916,'train')
        plan=[[rep,k,m] for rep,order in [(1,seq),(2,seq[::-1])] for k,m in order]
        check(len(plan)==102 and len(set(map(tuple,plan)))==102,'incomplete schedule')
        spec=dict(states=states,options=profiles,schedule=plan,source=PACK,script=f.sha(Path(__file__)),
                  helper=f.sha(Path(pr.__file__)),weight=pr.WEIGHTS['activity'],binary=expected['binary'],
                  dll=f.sha(EXE.with_name('cplex2210.dll')),build=f.sha(HOME/'digests.json'))
        f.publish(place/'plan.json',f.encoded(spec),verify)
        key=f.sha(place/'plan.json')
        receipts=[];choices={};frames={};answers=collections.defaultdict(dict)
        for repeat,k,m in plan:
            target=place/str(repeat)/k/m
            if not verify and not (target/'receipt.json').is_file():pr.available()
            source,state=pr.snapshot(k,states[k])
            folder,raw,receipt=pr.trial(target,[repeat,k,m],key,source,profiles[m],'replay',verify)
            r,=raw
            check(receipt['code']==0 and int(r['fresh'])==1 and r['status'] in ('Optimal','TimeLimit'),'status')
            f.inspect(r,state,'cut',answers[k])
            act,=f.rows(folder/'actions.csv')
            info,picks=inspect(folder/'first.txt',m,act,int(r['n']))
            prefix={v:r[v] for v in ('init_cols','oldpool','addH','attempts','valid')}
            check(frames.setdefault(k,(prefix,info))==(prefix,info),'batch or prefix changed')
            check(choices.setdefault((k,m),picks)==picks,'selection changed in reverse pass')
            record=dict(block=k,parent=states[k]['parent'],arm=m,repeat=repeat,input_sha=states[k]['sha'],
                        selection=f.digest(f.encoded(sorted(picks))),**info)
            record.update({c:r[c] for c in ('stage','n','status','bp','copy','root','lp','exact_s','exact',
                           'it','simplex','nodes','lb','ub','addH')})
            record.update({c:act[c] for c in ('packets','priced','submitted','witnesses')})
            receipts.append(record)
            if not verify and len(receipts)%6==0:
                pr.write(place/'progress.csv',f.table(receipts))
                print('finished',len(receipts),len(plan),flush=True)
        for row in receipts:
            k,m=row['block'],row['arm']
            row.update({'replace_'+j:len(choices[k,m]-choices[k,j]) for j in METHODS})
        f.publish(place/'first.csv',f.table(receipts),verify)
        print('Checked',len(receipts),'solves, triggered',sum(bool(choices[k,'N']) for k in states),
              'of',len(states),'fitting states, digest',f.sha(place/'first.csv'))


if __name__=='__main__':
    arg=argparse.ArgumentParser()
    arg.add_argument('mode',choices=('build','run','verify'))
    arg.add_argument('--name',default='initial')
    args=arg.parse_args()
    check(HOME.resolve()==HOME,'unexpected build path')
    if args.mode=='build':
        pr.available()
        builder.BASE=HOME
        builder.build(render(),2)
    else:
        experiment(args.mode=='verify',args.name)
