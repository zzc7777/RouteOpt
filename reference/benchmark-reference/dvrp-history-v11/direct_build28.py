"""Move mask editing to unseeded root pricing. No graph or proof modifications."""
from common28 import *
import live_build28
import argparse

DIRECT = pr.ROOT/'build/hp28-direct-core'
PROGRAM = DIRECT/'x/b/Release/dvrp_solve.exe'


def render():
    parts = live_build28.render()
    def change(file,a,b):
        s = parts[file].decode('utf8')
        req(s.count(a)==1,'unaligned direct interface: '+a)
        parts[file] = s.replace(a,b).encode('utf8')
    def edit(a,b):change('edit25.inc',a,b)
    def update(a,b):change('live28.inc',a,b)
    edit('shortlist27&&Rewrite27::policy=="rule"&&mode=="rule"&&!exhausted&&',
         '''!shortlist27&&Rewrite27::policy.empty()&&mode=="rule"&&!exhausted&&
               !inLoop&&seed.empty()&&batch==4&&passes==4&&!fan&&twin&&
               !pick&&!live&&!gain&&join.empty()&&cover.empty()&&''')
    change('inloop25.inc','    if(!liveMode28.empty())\n        Live28::supplement(d,y,cap,have,offered,p);',
           '    ensure(liveMode28.empty(),"live repairs belong to the direct pricing control");')
    update('std::set<Key>& have,int& offered,PricingResult& p)',
           'std::set<Key>& have,int& offered,Routes& send)')
    update('for(const auto& c:p.candidates)have.emplace(c.route.startKey,c.route.customerSequence);',
           'for(const auto& r:send)have.emplace(r.startKey,r.customerSequence);')
    update('p.candidates.push_back({route,cost,rc});',
           'have.emplace(k,keep);send.push_back(std::move(route));')
    edit('    if(inLoop)return false;\n    if(late?', '''    if(inLoop)return false;
    if(!liveMode28.empty()){
        if(w.fresh.size()!=1||w.past.pool.empty())return false;
        const int event=*w.fresh.begin();
        for(const auto& v:d.stage.customers)if(v.id!=event&&(!w.past.dual.contains(v.id)||
            !w.past.seen.contains(v.id)||!std::isfinite(w.past.dual.at(v.id))))return false;
    }
    if(late?''')
    # At the first cost price all states still use the solver's native
    # singletons. A surviving shortened sequence takes a slot only after
    # a fresh RC and physical verification. Keep the same total limit.
    edit('    if(transfer25&&st.calls>1){','''    if(!liveMode28.empty()){
        ensure(lp.phase==RmpPhase::Cost&&lp.duals->phase==RmpPhase::Cost&&
               !lp.duals->relaxCapacity&&lp.duals->stageId==d.stage.stageId,
               "not real uncut price");
        if(detail){
            for(const auto& [id,v]:y.customers)
                loopPrice<<d.stage.stageId<<','<<st.calls<<','<<id<<','<<v<<'\\n';
            for(const auto& [k,v]:y.externalStarts)
                loopPrice<<d.stage.stageId<<','<<st.calls<<','<<-k<<','<<v<<'\\n';
        }
        int derived=0;
        Live28::supplement(d,y,cap,have,derived,send);
        for(const auto& a:st.candidates){
            if(int(send.size())>=cap)break;
            const auto& r=a.r;
            const double rc=price(d,r,y);
            if(rc<-tol&&!have.contains({r.startKey,r.customerSequence}))submit(r,rc);
        }
    }else if(transfer25&&st.calls>1){''')
    edit('if(join=="X"||!liveMode28.empty())file(skipLog',
         '''if(!liveMode28.empty())file(loopPrice,"directprices28.csv","stage,round,row,dual");
        if(join=="X"||!liveMode28.empty())file(skipLog''')
    edit('mode="rule";batch=2;passes=4;shortlist27=true;Rewrite27::policy="rule";',
         'mode="rule";batch=4;passes=4;twin=true;shortlist27=false;Rewrite27::policy.clear();')
    edit('e.request27();e.activate();','e.generate();e.activate();')
    edit('int(st.candidates.size()),160,2*d.n()+4','int(st.candidates.size()),160,4*d.n()+4')
    return parts


def guard(verify=True):
    setup()
    pr.EXE = PROGRAM
    req(DIRECT.resolve()==DIRECT and PROGRAM.resolve()==PROGRAM,'redirected program')
    if verify:
        req(f.read(DIRECT/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed rendering or program')


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--verify',action='store_true')
    args=ap.parse_args()
    guard(args.verify)
    if not args.verify:
        with f.exclusive(OUT):
            pr.available()
            build25.builder.BASE=DIRECT
            build25.builder.build(render(),2)
            guard()
    print('Verified',f.sha(PROGRAM))
