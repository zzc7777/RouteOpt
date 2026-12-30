"""Fitting-only intervention on the first supply. Never used for deployment.

Hold the LP, graph and following search policy fixed. Build three possible sets
before adding anything. Truncate them to the same size, canonicalize the order,
and use just one. Repeat in reverse. These times include the diagnostic work.
"""
import argparse
from pathlib import Path
import collections
import math
import price_control as probe
import first_batch as fit

pr, f, check = probe.pr, probe.f, probe.check
HOME = pr.ROOT/'build/hp22-supply'
EXE = HOME/'x/b/Release/dvrp_solve.exe'
MODES = ['N','R2','S']
# N = learned, R2 = harmonic ranks x2, S = same learned model, new draw seed.
WRAPPER = r'''
void build(const StageData& d,const RmpDuals& y,Routes& out){
    auto& g=data;
    const auto tag=option("HP_FIRST_SUPPLY22");
    ensure(w.replay&&mode=="net"&&out.empty()&&seed==1222&&
           (tag=="N"||tag=="R2"||tag=="S")&&option("HP_CHECK22").empty()&&
           option("HP_DRAWPOWER22")=="2"&&option("HP_PACK22")=="rc","supply diagnostic only");
    const int use=tag=="N"?0:tag=="R2"?1:2;
    Routes candidates[3];
    Stats stats[3];
    size_t count[3]{},expanded[3]{};
    for(int j=0;j<3;++j){
        st={};g.generated=g.sent=g.expanded=0;
        if(j==1)g.prior.swap(g.scores);
        sample(d,y,candidates[j],j==1,j==2?1223u:1222u);
        if(j==1)g.prior.swap(g.scores);
        count[j]=g.generated;expanded[j]=g.expanded;stats[j]=st;
    }
    const auto cap=std::min(candidates[0].size(),std::min(candidates[1].size(),candidates[2].size()));
    std::ofstream file;
    file.exceptions(std::ios::badbit|std::ios::failbit);
    file.open("supply.txt");
    file<<std::setprecision(17)<<"B "<<cap;
    for(auto& z:candidates)file<<' '<<z.size();
    file<<'\n';
    for(const auto& [i,a]:y.customers)file<<"D "<<i<<' '<<a<<'\n';
    for(const auto& [i,a]:y.externalStarts)file<<"D "<<-i<<' '<<a<<'\n';
    for(int j=0;j<3;++j){
        auto& z=candidates[j];
        z.resize(cap);
        std::sort(z.begin(),z.end(),[](const StageRoute& a,const StageRoute& b){
            return std::tie(a.startKey,a.customerSequence)<std::tie(b.startKey,b.customerSequence);});
        for(const auto& q:z){
            file<<"P "<<j<<' '<<price(d,q,y)<<' '<<q.startKey;
            for(int i:q.customerSequence)file<<' '<<i;
            file<<'\n';
        }
    }
    file<<"E\n";
    out.swap(candidates[use]);
    g.generated=count[use];g.sent=cap;g.expanded=expanded[use];st=stats[use];
}
'''


def render():
    files=probe.render()
    def edit(file,a,b):
        s=files[file].decode()
        check(s.count(a)==1,'changed source '+a)
        files[file]=s.replace(a,b).encode()
    edit('graph.inc','std::vector<double> scores;','std::vector<double> scores,prior;')
    edit('graph.inc','g.outgoing.resize(N);','g.outgoing.resize(N);g.prior=g.scores;')
    edit('graph.inc','g.edges.push_back({u,v,rule});','g.edges.push_back({u,v,rule});g.prior[u*L+v]=rule;')
    edit('cover.inc','incoming(const Transport& g){','incoming(const Transport& g,bool rule){')
    edit('cover.inc','if(mode=="rule"){','if(rule){')
    edit('cover.inc','void build(const StageData& d,const RmpDuals& y,Routes& out){',
         'void sample(const StageData& d,const RmpDuals& y,Routes& out,bool rule,unsigned drawSeed){')
    edit('cover.inc','const auto arcs=incoming(g);','const auto arcs=incoming(g,rule);')
    edit('cover.inc','std::mt19937 rng(seed);','std::mt19937 rng(drawSeed);')
    edit('cover.inc','} // Sampling22', WRAPPER+'} // Sampling22')
    edit('selection.inc','audit=option("HP_CHECK22")=="1";','audit=false;')
    return files


def bind():
    pr.EXE,pr.DLL,pr.BUILD=EXE,EXE.with_name('cplex2210.dll'),HOME
    pr.render=render
    pr.guard()
    pr.WORK=HOME/'records'
    pr.WORK.mkdir(exist_ok=True)


def inspect(path, state):
    lines=path.read_text(encoding='ascii').splitlines()
    op,cap,*sizes=lines[0].split()
    cap=int(cap)
    check(op=='B' and len(sizes)==3 and cap==min(map(int,sizes))>=0 and
          max(map(int,sizes))<=min(160,4*len(state[3])+4) and lines[-1]=='E','matched size')
    dual={0:0.}
    routes=[[] for _ in MODES]
    for line in lines[1:-1]:
        kind,*values=line.split()
        if kind=='D':
            k,v=values
            check(int(k) not in dual and math.isfinite(float(v)),'dual')
            dual[int(k)]=float(v)
        else:
            j,rc,origin,*seq=values
            seq=tuple(map(int,seq))
            origin=int(origin)
            check(kind=='P' and j in ('0','1','2') and origin in state[4] and seq and
                  len(seq)==len(set(seq)) and set(seq)<=state[3].keys(),'column')
            cost,_=f.visit(state[4][origin],seq,state[3],state[5])
            score=cost-dual[-origin]-math.fsum(dual[x] for x in seq)
            check(score < -1.e-5,'nonnegative column')
            f.close(score,float(rc),1.e-6)
            routes[int(j)].append((origin,seq))
    check(set(dual)==set(state[3])|{-i for i in state[4]},'dual coverage')
    check(all(len(cols)==cap and cols==sorted(set(cols)) for cols in routes),'duplicates or order')
    return cap,dict(zip(MODES,routes,strict=True))


def experiment(verify):
    bind()
    output=pr.WORK/'equal'
    check(output.resolve()==output,'output')
    with f.exclusive(pr.WORK):
        states=fit.training(verify)
        control=dict(pr.arms()['Q12N'],HP_DRAWPOWER22='2',HP_PACK22='rc')
        modes={m:dict(control,HP_FIRST_SUPPLY22=m) for m in MODES}
        order=pr.cycle(states,MODES,122916,'train')
        tasks=[[t,k,m] for t,seq in [(1,order),(2,order[::-1])] for k,m in seq]
        check(len(tasks)==len(set(map(tuple,tasks)))==102,'incomplete design')
        plan=dict(states=states,methods=modes,schedule=tasks,script=f.sha(Path(__file__)),data=fit.PACK,
                  code=[f.sha(Path(x.__file__)) for x in (pr,probe,fit,probe.builder)],
                  binary=f.sha(EXE),runtime=f.sha(pr.DLL),weight=pr.WEIGHTS['activity'],
                  source=f.sha(HOME/'digests.json'),args=pr.PARAMS)
        f.publish(output/'plan.json',f.encoded(plan),verify)
        sign=f.sha(output/'plan.json')
        answers=collections.defaultdict(dict)
        logs=[];shared={}
        for t,k,m in tasks:
            place=output/str(t)/k/m
            if not verify and not (place/'receipt.json').is_file():pr.available()
            src,state=pr.snapshot(k,states[k])
            folder,rows,info=pr.trial(place,[t,k,m],sign,src,modes[m],'replay',verify)
            r,=rows
            check(info['code']==0 and r['status'] in ('Optimal','TimeLimit') and int(r['fresh'])==1,'solver')
            result=f.inspect(r,state,'cut',answers[k])
            path=folder/'supply.txt'
            cap,sets=inspect(path,state)
            identity=(f.sha(path),r['init_cols'],r['oldpool'],r['lp0'])
            check(shared.setdefault(k,identity)==identity,'initial LP, input or candidate frame changed')
            check(int(r['addH'])==cap,'accepted count differs from proposal count')
            log=dict(block=k,parent=states[k]['parent'],arm=m,repeat=t,input_sha=states[k]['sha'],
                     frame=identity[0],size=cap,action=f.digest(f.encoded(sets[m])),score=result)
            for b in MODES:
                log['replace_'+b]=len(set(sets[m])-set(sets[b]))
            for col in 'stage n status it lp bp copy simplex exact_s exact root nodes ub lb addH'.split():
                log[col]=r[col]
            logs.append(log)
            if not verify and len(logs)%6==0:
                pr.write(output/'progress.csv',f.table(logs))
                print('checked',len(logs),len(tasks),flush=True)
        f.publish(output/'supply.csv',f.table(logs),verify)
        print('Verified equal first supply',len(logs),'trials',f.sha(output/'supply.csv'))


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',choices=('build','run','verify'))
    args=cli.parse_args()
    check(HOME.resolve()==HOME,'build path')
    if args.action=='build':
        pr.available()
        probe.builder.BASE=HOME
        probe.builder.build(render(),2)
    else:
        experiment(args.action=='verify')
