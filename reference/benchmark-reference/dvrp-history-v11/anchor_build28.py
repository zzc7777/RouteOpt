"""Keep a new GNN repair on the currently feasible projected start, including depot."""
from common28 import *
import delta_build28
import argparse

EVENT=pr.ROOT/'build/hp28-anchor-core'
PROGRAM=EVENT/'x/b/Release/dvrp_solve.exe'


def render():
    parts=delta_build28.render()
    def change(path,key,replacement):
        s=parts[path].decode()
        req(s.count(key)==1,'novel-only anchor: '+key)
        parts[path]=s.replace(key,replacement).encode()
    def kernel(a,b):change('event28.inc',a,b)
    def edit(a,b):change('edit25.inc',a,b)
    edit('thread_local bool mix28;', 'thread_local bool mix28,anchor28;')
    edit('    mix28=option("HP_MIX28")=="1";','''    mix28=option("HP_MIX28")=="1";
    anchor28=option("HP_ANCHOR28")=="1";''')
    # The offline dump bypasses regular configuration. Give it the same
    # admission rule as the anchor policy before extracting input rows.
    edit('                auto input=e.inputs28();',
         '''                anchor28=true;
                auto input=e.inputs28();''')
    kernel('EventInput28 inputs28() {','''Option anchored28(Seq& q,int start,bool probeOnly)const{
    Option best;
    for(int j=0;j<=int(q.size());++j){
        q.insert(q.begin()+j,fresh);
        auto v=probe(q,start,j);
        q.erase(q.begin()+j);
        if(v.start!=start)continue;
        if(probeOnly)return v;
        if(v.dist<best.dist)best=v;
    }
    return best;
}
EventInput28 inputs28() {''')
    kernel('''        const int g=q.size()>=2&&direct.start<0?int(input.graph.size()):-1;''',
           '''        // All starts infeasible implies that this one is infeasible too.
        const bool blocked=direct.start<0 || (anchor28 && q.size()>=2 && direct.start!=z.start
            && anchored28(q,z.start,true).start<0);
        const int g=q.size()>=2&&blocked?int(input.graph.size()):-1;''')
    # If a different vehicle can serve x without removing anyone, its
    # ordinary insertion still owns the same key and has the same priority.
    kernel('        // One retained subsequence per real historical source.',
           '''        if(row.direct.start>=0){
            Seq order=oldOrder;
            const auto& ins=row.direct;
            order.insert(order.begin()+ins.gap,fresh);
            emit(a,order,ins,ins.dist-z.dist);
            if(starts.size()>1){
                auto second=probe(order,-1,ins.gap,ins.start);
                if(second.start>=0)emit(a,order,second,second.dist-z.dist);
            }
        }
        // One retained subsequence per real historical source.''')
    kernel('''        if(q.empty()){++st.skip28;continue;}
        // Solve the remaining placement problem exactly for the inherited
        // vehicle preference. An edit is unusable if no insertion is feasible.
        const Option ins=edited?position28(q,a.source):row.direct;
        ensure(!edited||(row.direct.start<0&&g>=0),"avoidable destruction");
        if(ins.start<0)continue;
        q.insert(q.begin()+ins.gap,fresh);
        if(edited){
            extras.push_back({row.index,std::move(q),ins,z.dist,displaced});
            continue;
        }
        emit(a,q,ins,ins.dist-z.dist);
        if(starts.size()>1){
            auto second=probe(q,-1,ins.gap,ins.start);
            if(second.start>=0)emit(a,q,second,second.dist-z.dist);
        }''','''        if(!edited)continue;
        ensure(g>=0&&(anchor28||row.direct.start<0),"avoidable destruction");
        if(q.empty()){++st.skip28;continue;}
        const Option ins=anchor28?anchored28(q,z.start,false):position28(q,a.source);
        if(ins.start<0)continue;
        ensure(!anchor28||ins.start==z.start,"wrong vehicle for anchored adjustment");
        q.insert(q.begin()+ins.gap,fresh);
        extras.push_back({row.index,std::move(q),ins,z.dist,displaced});''')
    kernel('if(starts.size()>1)append(probe(b.route', 'if(!anchor28&&starts.size()>1)append(probe(b.route')
    return parts


def guard(verify=True):
    setup()
    pr.EXE=PROGRAM
    req(EVENT.resolve()==EVENT and PROGRAM.resolve()==PROGRAM,'unexpected anchored build')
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
    print('Verified anchored',f.sha(PROGRAM))
