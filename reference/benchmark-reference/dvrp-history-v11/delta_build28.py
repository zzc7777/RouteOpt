"""Preserve every baseline column and its priority before emitting any GNN edit."""
from common28 import *
import blocked_build28
import argparse

EVENT=pr.ROOT/'build/hp28-delta-core'
PROGRAM=EVENT/'x/b/Release/dvrp_solve.exe'


def render():
    parts=blocked_build28.render()
    def change(path,key,replacement):
        s=parts[path].decode()
        req(s.count(key)==1,'novel-only anchor: '+key)
        parts[path]=s.replace(key,replacement).encode()
    def kernel(a,b):change('event28.inc',a,b)
    def edit(a,b):change('edit25.inc',a,b)
    change('policy25.inc','bool planned{},fresh{},same{};', 'bool planned{},fresh{},same{},novel28{};')
    edit('thread_local std::string liveMode28;', 'thread_local bool mix28;\nthread_local std::string liveMode28;')
    edit('    liveMode28=option("HP_LIVE28");','''    liveMode28=option("HP_LIVE28");
    mix28=option("HP_MIX28")=="1";
    ensure(!mix28||liveMode28=="mask","mix requires learned repair");''')
    edit('ncut28{},changed28{},event28{};', 'ncut28{},changed28{},event28{},skip28{},novel28{};')
    edit('changed28,event28"', 'changed28,event28,skip28,novel28"')
    edit("<<a.changed28<<','<<a.event28","<<a.changed28<<','<<a.event28<<','<<a.skip28<<','<<a.novel28")
    kernel('    for(const auto& row:input.rows){','''    struct Extra {int owner; Seq route; Option ins; double base,displaced;};
    std::vector<Extra> extras;
    for(const auto& row:input.rows){''')
    kernel('        if(q.empty())continue;', '        if(q.empty()){++st.skip28;continue;}')
    kernel('''        auto propose=[&](const Option& v){
            if(v.start<0)return;
            const auto count=st.candidates.size();
            // Price the lost visits at the last known customer dual. This
            // keeps the original deterministic historical queue comparable.
            emit(a,q,v,v.dist-z.dist+displaced);
            if(edited&&st.candidates.size()>count){
                const auto& r=st.candidates.back().r;
                st.known28.emplace(r.startKey,r.customerSequence);
            }
        };
        propose(ins);
        if(starts.size()>1)propose(probe(q,-1,ins.gap,ins.start));''','''        if(edited){
            extras.push_back({row.index,std::move(q),ins,z.dist,displaced});
            continue;
        }
        emit(a,q,ins,ins.dist-z.dist);
        if(starts.size()>1){
            auto second=probe(q,-1,ins.gap,ins.start);
            if(second.start>=0)emit(a,q,second,second.dist-z.dist);
        }
    }
    // Every old and directly insertable physical key already has an owner.
    // emit() never updates an existing key. An alternate history can only
    // extend the library, never change a shared entry or its priority.
    for(const auto& b:extras){
        auto append=[&](const Option& v){
            if(v.start<0)return;
            const auto n0=st.candidates.size();
            emit(templates[b.owner],b.route,v,v.dist-b.base+b.displaced);
            if(st.candidates.size()>n0){
                st.candidates.back().novel28=true;
                ++st.novel28;
            }
        };
        append(b.ins);
        if(starts.size()>1)append(probe(b.route,-1,b.ins.gap,b.ins.start));''')
    edit('st.changed28+=st.known28.contains({r.startKey,r.customerSequence});',
         'st.changed28+=st.candidates[c.rank].novel28;')
    edit('    if(transfer25&&st.calls>1){','''    if(mix28&&st.novel28){
        // Only this diagnostic alternates the two streams. Both streams
        // use the fixed historical order, the real RC, and the same total cap.
        int cur[2]={};
        bool empty[2]={};
        int turn=0;
        while(int(send.size())<cap&&(!empty[0]||!empty[1])){
            if(empty[turn])turn=1-turn;
            int& j=cur[turn];
            bool found=false;
            while(j<int(st.candidates.size())){
                const auto& c=st.candidates[j++];
                if(int(c.novel28)!=turn)continue;
                const auto& r=c.r;
                const double rc=price(d,r,y);
                if(rc>=-tol||have.contains({r.startKey,r.customerSequence}))continue;
                submit(r,rc);
                st.event28+=c.fresh;
                st.changed28+=c.novel28;
                found=true;
                break;
            }
            if(!found)empty[turn]=true;
            turn=1-turn;
        }
    }else if(transfer25&&st.calls>1){''')
    return parts


def guard(verify=True):
    setup()
    pr.EXE=PROGRAM
    req(EVENT.resolve()==EVENT and PROGRAM.resolve()==PROGRAM,'unexpected delta build')
    if verify:
        req(f.read(EVENT/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed differential repair build')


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
    print('Verified delta',f.sha(PROGRAM))
