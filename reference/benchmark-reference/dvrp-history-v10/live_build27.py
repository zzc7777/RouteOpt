"""Isolated current-price repair build. The already tested v10 core stays fixed."""
from common27 import *
import build27
import argparse

LIVE=pr.ROOT/'build/hp27-priced-core'
BINARY=LIVE/'x/b/Release/dvrp_solve.exe'
EXT=['feedback27.inc','cache27.inc','reprice27.inc']


def render():
    parts=build27.render()
    for name in EXT:
        req(name not in parts,'name collision')
        parts[name]=(HERE/name).read_bytes()
    def change(file,a,b):
        s=parts[file].decode('utf8').replace('\r\n','\n')
        req(s.count(a)==1,'missing anchor in '+file+' '+a)
        parts[file]=s.replace(a,b).encode('utf8')
    def actor(a,b):change('rewrite27.hpp',a,b)
    def outer(a,b):change('edit25.inc',a,b)
    def action(a,b):change('actions27.inc',a,b)
    def quote(a,b):change('inloop25.inc',a,b)
    actor('predict(const Graph& g)const{','predict(const Graph& g,std::vector<Z>* cache=nullptr)const{')
    actor('std::vector<Y> values(n);','std::vector<Y> values(n);if(cache)cache->resize(n);')
    actor('temp[t]=std::max(0.f,b[t]+dot(w,','float h=b[t]+dot(w,')
    actor('other[g.customer[j]].data(),Width));','''other[g.customer[j]].data(),Width);
                if(cache)(*cache)[j][t]=h;
                temp[t]=std::max(0.f,h);''')
    outer('#include "rewrite27.hpp"','#include "rewrite27.hpp"\n#include "feedback27.inc"')
    outer('    detail=option("HP_TRACE25")=="1";','''    Rewrite27::configure();
    detail=option("HP_TRACE25")=="1";''')
    outer('void begin(){st=State{};','void begin(){Rewrite27::resetStage();st=State{};')
    outer('struct Engine {','#include "cache27.inc"\nstruct Engine {')
    outer('#include "actions27.inc"','#include "actions27.inc"\n#include "reprice27.inc"')
    outer('            file(Rewrite27::edits,','''            if(!Rewrite27::response.empty()){
                file(Rewrite27::logOrders,"live_order27.csv","round,idx");
                file(Rewrite27::logActions,"live_actions27.csv","round,mother,op,left,right,start,gap,seq,value,attempt");
                Rewrite27::logY.open("live_y27.bin",std::ios::binary);
                Rewrite27::logY.exceptions(std::ios::badbit|std::ios::failbit);
            }
            file(Rewrite27::edits,''')
    action('Rewrite27::Span* cut)const{','''Rewrite27::Span* cut,
        const std::vector<double>* prices=nullptr,double payment=0.,double marginal=0.)const{''')
    action('const double solo=d.sourceDistances.at(0)[fresh]+edge[fresh][n+1];',
           'const double solo=prices?marginal:d.sourceDistances.at(0)[fresh]+edge[fresh][n+1];')
    action('const double base=-a.rc+','const double base=prices?payment:-a.rc+')
    action('paid+=previous[u];','paid+=(prices?(*prices)[u]:previous[u]);')
    action('float value,int attempt){','float value,int attempt,bool quoting=false){')
    action('                Rewrite27::edits<<a.id','''                if(quoting)Rewrite27::logActions<<st.calls<<',';
                (quoting?Rewrite27::logActions:Rewrite27::edits)<<a.id''')
    action('            else if(value>pool[pos->second].value)pool[pos->second]=std::move(b);',
           '''            else if(!quoting&&value>pool[pos->second].value)pool[pos->second]=std::move(b);
            if(quoting)Rewrite27::memory.offers.push_back(pos->second);''')
    action('output=model.predict(g);','output=model.predict(g,response.empty()?nullptr:&memory.hidden);')
    action('        st.variants=int(st.candidates.size());','''        st.variants=int(st.candidates.size());
        if(!response.empty()){
            memory.graph=std::move(g);
            memory.saved=std::move(templates);
            memory.initial=std::move(output);
            memory.stage=s.stageId;
        }''')
    quote('    for(std::size_t i=0;i<st.candidates.size()&&offered<cap;++i){',
          '''    const bool reedit=!Rewrite27::response.empty();
    if(reedit){
        Engine engine(d,w.past,d.index.at(*w.fresh.begin()));
        engine.respond27(y,cap);z.generatedH=st.kept;
    }
    auto& order=Rewrite27::memory.offers;
    const auto size=reedit?order.size():st.candidates.size();
    for(std::size_t j=0;j<size&&offered<cap;++j){
        const std::size_t i=reedit?std::size_t(order[j]):j;''')
    return parts


def guard(check=True):
    setup()
    req(LIVE.resolve()==LIVE and BINARY.resolve()==BINARY,'redirected live build')
    pr.EXE=BINARY
    if check:req(f.read(LIVE/'digests.json')==dict(binary=f.sha(BINARY),
        **{k:f.digest(v)for k,v in render().items()}),'changed live binary or inputs')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--verify',action='store_true')
    p.add_argument('--check',action='store_true')
    a=p.parse_args()
    guard(a.verify)
    if not a.verify:
        parts=render()
        print('Current LP renderer',len(parts),'files',flush=True)
        if not a.check:
            with f.exclusive(OUT):
                pr.available()
                build25.builder.BASE=LIVE
                build25.builder.build(parts,2)
                guard()
    if not a.check:print('Verified binary',f.sha(BINARY))
