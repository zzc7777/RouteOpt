"""Conditional graph editor. Intervene only if x cannot enter the old sequence."""
from common28 import *
import event_build28
import argparse

EVENT=pr.ROOT/'build/hp28-blocked-core'
PROGRAM=EVENT/'x/b/Release/dvrp_solve.exe'


def render():
    parts=event_build28.render()
    body=parts['event28.inc'].decode()
    def edit(a,b):
        nonlocal body
        req(body.count(a)==1,'unknown event code: '+a)
        body=body.replace(a,b)
    # The identical gap operator either accepts the old order, or tries the
    # one subsequence decided by the graph. No learned order of candidate routes.
    edit('    Option base;', '    Option base,direct;')
    edit('EventInput28 inputs28() {','''Option position28(Seq& q,int preferred)const{
    Option best;
    for(int j=0;j<=int(q.size());++j){
        q.insert(q.begin()+j,fresh);
        auto v=probe(q,preferred,j);
        if(v.start>=0&&v.dist<best.dist)best=v;
        q.erase(q.begin()+j);
    }
    return best;
}
EventInput28 inputs28() {''')
    edit('''        const int g=q.size()>=2?int(input.graph.size()):-1;
        input.rows.push_back({i,g,std::move(q),z});''','''        const auto direct=position28(q,a.source);
        const int g=q.size()>=2&&direct.start<0?int(input.graph.size()):-1;
        input.rows.push_back({i,g,std::move(q),z,direct});''')
    edit('if(starts.size()>1&&g>=0){','if(starts.size()>1&&oldOrder.size()>=2){')
    edit('''        Option ins;
        for(int j=0;j<=int(q.size());++j){
            q.insert(q.begin()+j,fresh);
            auto v=probe(q,a.source,j);
            if(v.start>=0&&v.dist<ins.dist)ins=v;
            q.erase(q.begin()+j);
        }''','''        const Option ins=edited?position28(q,a.source):row.direct;
        ensure(!edited||(row.direct.start<0&&g>=0),"avoidable destruction");''')
    parts['event28.inc']=body.encode()
    return parts


def guard(verify=True):
    setup()
    pr.EXE=PROGRAM
    req(EVENT.resolve()==EVENT and PROGRAM.resolve()==PROGRAM,'unexpected build path')
    if verify:
        req(f.read(EVENT/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed conditional build or program')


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
    print('Verified conditional program',f.sha(PROGRAM))
