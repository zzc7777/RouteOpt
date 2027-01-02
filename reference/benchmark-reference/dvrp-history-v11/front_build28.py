"""Shift only the first historical batch to initialization. No altered LP basis."""
from common28 import *
import delta_build28
import argparse

EVENT=pr.ROOT/'build/hp28-front-core'
PROGRAM=EVENT/'x/b/Release/dvrp_solve.exe'


def render():
    parts=delta_build28.render()
    def edit(key,value):
        s=parts['edit25.inc'].decode()
        req(s.count(key)==1,'first-batch anchor '+key)
        parts['edit25.inc']=s.replace(key,value).encode()
    edit('thread_local bool mix28;', 'thread_local bool mix28,front28;')
    edit('    mix28=option("HP_MIX28")=="1";','''    mix28=option("HP_MIX28")=="1";
    front28=option("HP_FRONT28")=="1";
    ensure(!front28||!liveMode28.empty(),"missing event repair for early batch");''')
    edit('event28{},skip28{},novel28{};', 'event28{},skip28{},novel28{},frontnew28{},frontx28{};')
    edit('event28,skip28,novel28"', 'event28,skip28,novel28,frontnew28,frontx28"')
    edit("<<a.skip28<<','<<a.novel28","<<a.skip28<<','<<a.novel28<<','<<a.frontnew28<<','<<a.frontx28")
    anchor='bool initialize(const StageData& d,DVRP_RmpController& rmp,bool clear,bool& warm){'
    edit(anchor,anchor+'''
    if(front28){
        if(mode.empty()||st.calls||!d.stage.stageId||w.fresh.size()!=1||
           w.past.pool.empty()||d.n()<2)return false;
        ensure(root&&rmp.columns().empty()&&!warm,"invalid early master");
        const int event=*w.fresh.begin();
        for(const auto& v:d.stage.customers)if(v.id!=event&&(!w.past.dual.contains(v.id)||
            !w.past.seen.contains(v.id)||!std::isfinite(w.past.dual.at(v.id))))return false;
        auto& z=w.z;
        auto start=Tick::now();
        {
            Engine e(d,w.past,d.index.at(event));
            e.generate();e.activate();
        }
        z.generatedH=st.kept;
        if(!st.kept){z.build+=sec(start);return false;}
        const int limit=std::min({st.kept,160,2*d.n()+4});
        Routes head;head.reserve(limit);
        std::ofstream file;
        if(detail){
            file.open("front28.csv");file.exceptions(std::ios::failbit|std::ios::badbit);
            file<<"stage,start,seq,novel\\n";
        }
        auto add=[&](const Edit& c){
            ensure(c.r.customerSequence.size()>1&&validTrial(d,c.r),"invalid early edit");
            head.push_back(c.r);
            st.frontx28+=c.fresh;
            st.frontnew28+=c.novel28;
            if(detail)file<<d.stage.stageId<<','<<c.r.startKey<<','<<routeKey(c.r.customerSequence)
                          <<','<<int(c.novel28)<<'\\n';
        };
        if(mix28&&st.novel28){
            int pos[2]={};
            while(int(head.size())<limit){
                const auto before=head.size();
                for(int flag=0;flag<2&&int(head.size())<limit;++flag){
                    int& j=pos[flag];
                    while(j<st.kept&&int(st.candidates[j].novel28)!=flag)++j;
                    if(j<st.kept)add(st.candidates[j++]);
                }
                ensure(head.size()>before,"incomplete initial merge");
            }
        }else for(int j=0;j<limit;++j)add(st.candidates[j]);
        std::sort(head.begin(),head.end(),[](const auto& a,const auto& b){
            return std::tie(a.startKey,a.customerSequence)<std::tie(b.startKey,b.customerSequence);
        });
        st.seedExtra=int(head.size());
        st.calls=1;
        z.build+=sec(start);
        start=Tick::now();
        rmp.addInitialRoutes(true); // same default singletons and empty returns as cold
        const auto base=rmp.columns().size();
        for(const auto& q:head)observeAction(st.starterTag,0,q);
        rmp.addRoutes(head);
        ensure(rmp.columns().size()==base+head.size(),"duplicate or missing startup column");
        z.initialCols=rmp.columns().size();
        z.add+=sec(start);
        return true;
    }''')
    edit('    if(late?(!deferred||!st.calls):(deferred&&st.calls))return false;',
         '''    if(front28&&!st.calls)return false;
    if(late?(!deferred||!st.calls):(deferred&&st.calls))return false;''')
    return parts


def guard(verify=True):
    setup()
    pr.EXE=PROGRAM
    req(EVENT.resolve()==EVENT and PROGRAM.resolve()==PROGRAM,'unexpected first-batch build')
    if verify:
        req(f.read(EVENT/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed first-batch build')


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
    print('Verified first-batch program',f.sha(PROGRAM))
