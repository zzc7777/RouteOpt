"""Event-conditioned one-shot repair. Only a frozen research replica is built."""
from common28 import *
import argparse
import timing28

EVENT = pr.ROOT/'build/hp28-event-core'
PROGRAM = EVENT/'x/b/Release/dvrp_solve.exe'


def render():
    parts=timing28.render('arrival')
    parts['event28.inc']=(HERE/'event28.inc').read_bytes()
    def replace(text,key,value):
        req(text.count(key)==1,'event kernel anchor: '+key)
        return text.replace(key,value)
    def edit(a,b):
        parts['edit25.inc']=replace(parts['edit25.inc'].decode('utf8'),a,b).encode('utf8')

    # Preserve exactly the v4 virtual-node features, replacing the transient
    # price with the previous customer dual and the standalone cost of x.
    g=parts.pop('live28.inc').decode('utf8')
    g=g[g.index('namespace Live28 {'):g.index('// Fixed retained order')]
    g=replace(g,'namespace Live28 {','namespace EventObs28 {')
    g=replace(g,'const RmpDuals& y,int limit','const Routes& routes')
    g=replace(g,'const int sink=g.n+1;', '''const int sink=g.n+1,limit=int(routes.size());
    const double standalone=d.sourceDistances.at(0)[event]+edge[event][sink];
    auto value=[&](int c){return c==x?standalone:w.past.dual.at(c);};''')
    g=replace(g,'st.candidates[p].r','routes[p]')
    g=replace(g,'margin=k?y.externalStarts.at(k):0.','margin=0.')
    req(g.count('y.customers.at(c)')==2,'changed price layout')
    g=g.replace('y.customers.at(c)','value(c)')+'}\n'
    edit('#include "live28.inc"','')
    edit('struct Mother {',g+'struct Mother {')
    edit('    ActionTag bank28{};', '''    ActionTag bank28{},input28{};
    int nsource28{},ncut28{},changed28{},event28{};''')
    edit('quote_tag,bank28"','quote_tag,bank28,input28,nsource28,ncut28,changed28,event28"')
    edit("<<a.bank28",'''<<a.bank28<<','<<a.input28<<','<<a.nsource28<<','<<a.ncut28
           <<','<<a.changed28<<','<<a.event28''')
    edit('    void generate(){','''#include "event28.inc"
    void generate(){
        if(!liveMode28.empty()){eventRepair28();return;}''')
    edit('            if(!liveMode28.empty())continue;\n            Option ins;', '            Option ins;')
    edit('        Live28::offer(d,y,cap,have,send,submit);\n    }else if(transfer25&&st.calls>1){',
         '    }\n    if(transfer25&&st.calls>1){')
    edit('            st.sentDrop+=st.candidates[c.rank].released!=0;',
         '''            st.sentDrop+=st.candidates[c.rank].released!=0;
            if(!liveMode28.empty()&&st.candidates[c.rank].fresh){
                ++st.event28;
                st.changed28+=st.known28.contains({r.startKey,r.customerSequence});
            }''')
    # Dump real training parents before any inference, child or current solve.
    edit('''                e.generate();e.activate();
                const int limit=std::min({int(st.candidates.size()),160,4*d.n()+4});
                for(int i=0;i<limit;++i){
                    const auto& a=st.candidates[i];
                    meta<<cnt<<' '<<a.parent<<' '<<a.r.startKey<<' '
                        <<routeKey(a.r.customerSequence)<<'\\n';
                }''','''                auto input=e.inputs28();
                for(const auto& row:input.rows)if(row.graphIndex>=0){
                    const auto& r=input.graph.at(row.graphIndex);
                    meta<<cnt<<' '<<e.templates[row.index].id<<' '<<r.startKey<<' '
                        <<routeKey(r.customerSequence)<<'\\n';
                }''')
    return parts


def guard(verify=True):
    setup()
    pr.EXE=PROGRAM
    req(EVENT.resolve()==EVENT and PROGRAM.resolve()==PROGRAM,'unexpected build path')
    if verify:
        req(f.read(EVENT/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed event build or program')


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
    print('Verified event program',f.sha(PROGRAM))
