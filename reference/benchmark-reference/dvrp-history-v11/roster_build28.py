"""Test complete dispatch coverage before the first LP. No artificial bound or warm basis."""
from common28 import *
import delta_build28
import argparse

EVENT=pr.ROOT/'build/hp28-roster-core'
PROGRAM=EVENT/'x/b/Release/dvrp_solve.exe'


def render():
    parts=delta_build28.render()
    def change(path,key,replacement):
        s=parts[path].decode()
        req(s.count(key)==1,'novel-only anchor: '+key)
        parts[path]=s.replace(key,replacement).encode()
    def edit(a,b):change('edit25.inc',a,b)
    edit('thread_local bool mix28;', 'thread_local bool mix28,roster28;')
    edit('    mix28=option("HP_MIX28")=="1";','''    mix28=option("HP_MIX28")=="1";
    roster28=option("HP_ROSTER28")=="1";
    ensure(!roster28||!liveMode28.empty(),"no history method for roster");''')
    edit('event28{},skip28{},novel28{};',
         'event28{},skip28{},novel28{},roster28{}; ActionTag rostertag28{};')
    edit('event28,skip28,novel28"', 'event28,skip28,novel28,roster28,rostertag28"')
    edit("<<a.skip28<<','<<a.novel28",
         "<<a.skip28<<','<<a.novel28<<','<<a.roster28<<','<<a.rostertag28")
    anchor='bool initialize(const StageData& d,DVRP_RmpController& rmp,bool clear,bool& warm){'
    edit(anchor,anchor+'''
    if(roster28){
        if(mode.empty()||st.calls||!d.stage.stageId||w.fresh.size()!=1||
           w.past.pool.empty()||d.n()<2)return false;
        ensure(root&&rmp.columns().empty()&&!warm,"invalid beginning of master");
        const int x=*w.fresh.begin();
        for(const auto& v:d.stage.customers)if(v.id!=x&&(!w.past.dual.contains(v.id)||
            !w.past.seen.contains(v.id)||!std::isfinite(w.past.dual.at(v.id))))return false;
        auto t=Tick::now();
        auto& z=w.z;
        Completion repair{d,x};
        if(!repair.project()||!repair.insert(repair.base,x)){
            z.build+=sec(t);return false;
        }
        Routes extra;
        std::set<int> seen,used;
        for(const auto& q:repair.base){
            ensure(validTrial(d,q),"invalid projected vehicle");
            if(q.startKey)ensure(used.insert(q.startKey).second,"duplicate start");
            for(int v:q.customerSequence)
                ensure(d.index.contains(v)&&seen.insert(v).second,"duplicate customer");
            if(q.customerSequence.size()>=2)extra.push_back(q);
        }
        ensure(seen.size()==d.stage.customers.size()&&used.size()==d.stage.externalStarts.size(),
               "incomplete dispatch coverage");
        if(extra.empty()){z.build+=sec(t);return false;}
        if(detail){
            std::ofstream file("roster28.txt");
            file.exceptions(std::ios::failbit|std::ios::badbit);
            for(const auto& q:repair.base){
                file<<q.startKey;
                for(int c:q.customerSequence)file<<' '<<c;
                file<<'\\n';
            }
        }
        // All singletons and empty returns are in the ordinary startup.
        // Only complete coverage is added. The network runs later as usual.
        std::sort(extra.begin(),extra.end(),[](const auto& a,const auto& b){
            return std::tie(a.startKey,a.customerSequence)<std::tie(b.startKey,b.customerSequence);
        });
        st.roster28=int(extra.size());
        for(const auto& q:extra)observeAction(st.rostertag28,0,q);
        z.build+=sec(t);t=Tick::now();
        rmp.addInitialRoutes(true);
        const auto n0=rmp.columns().size();
        rmp.addRoutes(extra);
        ensure(rmp.columns().size()==n0+extra.size(),"missing additional routes");
        z.initialCols=rmp.columns().size();
        z.add+=sec(t);
        return true;
    }''')
    return parts


def guard(verify=True):
    setup()
    pr.EXE=PROGRAM
    req(EVENT.resolve()==EVENT and PROGRAM.resolve()==PROGRAM,'unexpected roster build')
    if verify:
        req(f.read(EVENT/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed dispatch build')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--verify',action='store_true')
    a=cli.parse_args()
    guard(a.verify)
    if not a.verify:
        with f.exclusive(OUT):
            pr.available()
            build25.builder.BASE=EVENT
            build25.builder.build(render(),2)
            guard()
    print('Verified roster',f.sha(PROGRAM))
