"""Build an isolated executable. All substitutions target the frozen v8 source."""
from common27 import *
import argparse

FILES=('rewrite27.hpp','actions27.inc')


def render():
    parts=build25.render()
    for file in FILES:
        req(file not in parts,'file collision')
        parts[file]=(HERE/file).read_bytes()
    s=parts['edit25.inc'].decode('utf8').replace('\r\n','\n')
    def insert(old,new):
        nonlocal s
        req(s.count(old)==1,'anchor '+old)
        s=s.replace(old,new)
    insert('#include "policy25.inc"','#include "policy25.inc"\n#include "rewrite27.hpp"')
    insert('    if(mode=="net")network.load(option("HP_MODEL25"));','''    Rewrite27::policy=option("HP_ACTION27");
    if(!Rewrite27::policy.empty()){
        auto& act=Rewrite27::policy;
        bool neural=act=="direct"||act=="fixed"||act=="whole";
        ensure((neural||act=="rule")&&mode==(neural?"net":"rule")&&
               twin&&inLoop==1&&seed=="M"&&strategy==2&&batch==2&&passes==4&&
               exhausted&&option("HP_HANDOFF25")=="O"&&!fan&&!pick&&!live&&!gain&&
               !sets25&&!span&&!transfer25&&!planDrop&&!familyDrop&&!inheritOnly&&
               !eventFeatures&&!scaled&&!quota&&!releaseOne&&portfolio.empty()&&
               sharing.empty()&&life.empty()&&join.empty()&&option("HP_MODEL25").empty()&&
               neural!=option("HP_MODEL27").empty(),"isolated route policy");
        if(neural)Rewrite27::model.load(option("HP_MODEL27"));
    }else if(mode=="net")network.load(option("HP_MODEL25"));''')
    insert('    if(detail){\n        if(inLoop){','''    if(detail){
        if(!Rewrite27::policy.empty()){
            file(Rewrite27::edits,"actions27.csv","mother,op,left,right,start,gap,seq,value,attempt");
            Rewrite27::graph.open("inputs27.bin",std::ios::binary);
            Rewrite27::visits.open("orders27.txt");
            for(auto stream:{&Rewrite27::graph,&Rewrite27::visits})
                stream->exceptions(std::ios::badbit|std::ios::failbit);
        }
        if(inLoop){''')
    insert('    void generate(){\n        project();','''#include "actions27.inc"
    void generate(){
        if(!Rewrite27::policy.empty()){directRewrite27();return;}
        project();''')
    insert('        if(mode=="net"){\n            auto t=Tick::now();network.predict(lib,st.groups);',
           '''        if(mode=="net"&&Rewrite27::policy.empty()){
            auto t=Tick::now();network.predict(lib,st.groups);''')
    insert('    if(!repair.project()||!repair.insert(repair.base,x)){','''    if(!Rewrite27::policy.empty()){
        for(auto& v:d.stage.customers)if(v.id!=x&&(!w.past.dual.contains(v.id)||
                !w.past.seen.contains(v.id)||!std::isfinite(w.past.dual.at(v.id)))){
            w.z.build+=sec(t);return false;
        }
    }
    if(!repair.project()||!repair.insert(repair.base,x)){''')
    insert('    std::ifstream in(w.input);ensure(in.good(),"missing training states");','''    std::ifstream in(w.input);ensure(in.good(),"missing training states");
    const bool rewrite=option("HP_DUMP27")=="1";
    if(rewrite)Rewrite27::test();''')
    insert('            Engine e(d,h,x);e.generate();','''            Engine e(d,h,x);
            if(rewrite){
                e.project();auto graph=e.graph27();e.write27(meta,bin,cnt,graph);
            }else e.generate();''')
    parts['edit25.inc']=s.encode('utf8')
    return parts


def guard(check=True):
    setup()
    if check:
        req(f.read(BASE/'digests.json')==dict(binary=f.sha(EXE),**{k:f.digest(v)for k,v in render().items()}),
            'mismatched 27 kernel or executable')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--verify',action='store_true')
    p.add_argument('--check',action='store_true')
    a=p.parse_args()
    guard(a.verify)
    if not a.verify:
        parts=render()
        print('Direct-edit renderer',len(parts),'files',flush=True)
        if not a.check:
            with f.exclusive(OUT):
                pr.available()
                build25.builder.BASE=BASE
                build25.builder.build(parts,2)
                guard()
    if not a.check:print('Verified binary',f.sha(EXE))
