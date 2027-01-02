"""Render a separate v9 executable. Never rebuild a frozen v8 binary."""
from exchange26 import pr,req,HERE,V8,OUT,f,os
import build25
import argparse

BASE=pr.ROOT/'build/hp26-core'
EXE=BASE/'x/b/Release/dvrp_solve.exe'
EXTRA=('model26.hpp','market26.hpp','order_dp26.hpp','supply26.inc')


def render():
    src=build25.render()
    for p in EXTRA:
        req(p not in src,'foreign header')
        src[p]=(HERE/p).read_bytes()
    def replace(path,what,new):
        body=src[path].decode('utf8').replace('\r\n','\n')
        req(body.count(what)==1,'unrecognized source: '+what)
        src[path]=body.replace(what,new).encode('utf8')
    def patch(key,content):
        replace('edit25.inc',key,content)
    replace('x/logic.hpp','#include "ports.hpp"','#include "ports.hpp"\n#include "../model26.hpp"')
    patch('thread_local std::string mode;','''thread_local std::string mode,family26;
thread_local history26::Network model26;
thread_local std::ofstream valueLog26,trimLog26;''')
    patch('    if(mode=="net")network.load(option("HP_MODEL25"));','''    family26=option("HP_FAMILY26");
    if(!family26.empty()){
        const bool neural=family26=="net"||family26=="guide";
        ensure((neural||family26=="plan"||family26=="ref")&&mode==(neural?"net":"rule")&&
               !fan&&batch==2&&passes==1&&seed=="M"&&strategy==2&&twin&&
               !pick&&!span&&!live&&!quota&&!gain&&!sets25&&!planDrop&&!familyDrop&&
               !releaseOne&&!inheritOnly&&!inLoop&&!transfer25&&portfolio.empty()&&
               sharing.empty()&&join.empty()&&life.empty()&&option("HP_HANDOFF25").empty()&&
               option("HP_MODEL25").empty()&&neural!=option("HP_MODEL26").empty(),
               "ordered repair must be the only history policy");
        if(neural)model26.load(option("HP_MODEL26"));
    }else if(mode=="net")network.load(option("HP_MODEL25"));''')
    patch('        if(inLoop){\n            file(loopLog,','''        if(!family26.empty()){
            file(valueLog26,"values26.csv","stage,row,reference,value,unit");
            file(trimLog26,"trim26.csv","stage,order");
        }
        if(inLoop){
            file(loopLog,''')
    patch('bool initialize(const StageData& d,','#include "supply26.inc"\nbool initialize(const StageData& d,')
    patch('''    if(!repair.project()||!repair.insert(repair.base,x)){
        w.z.build+=sec(t);return false;
    }
    auto& starter=repair.base;''','''    if((!family26.empty()&&!historyAvailable26(d,x))||!repair.project()){
        w.z.build+=sec(t);return false;
    }
    Routes prior26;
    if(!family26.empty())prior26=repair.base;
    if(!repair.insert(repair.base,x)){
        w.z.build+=sec(t);return false;
    }
    auto& starter=repair.base;''')
    patch('''    if(batch||fan||mode=="net"){
        Engine e(d,w.past,d.index.at(x));''','''    if(!family26.empty()){
        prepare26(d,x,prior26,starter,neighbors,seen);
    }else if(batch||fan||mode=="net"){
        Engine e(d,w.past,d.index.at(x));''')
    return src


def guard(check=True):
    req(OUT.resolve()==OUT and BASE.resolve()==BASE and EXE.resolve()==EXE,'redirected build')
    OUT.mkdir(parents=True,exist_ok=True)
    pr.WORK=OUT;pr.EXE=EXE
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.BELOW_NORMAL_PRIORITY_CLASS)
    req(f.digest((pr.V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n'))==
        f.read(pr.V1/'protocol.json')['sha256_lf']['parents.csv'],'changed partition')
    if check:
        req(f.read(BASE/'digests.json')==dict(binary=f.sha(EXE),**{k:f.digest(v) for k,v in render().items()}),
            'build mismatch, use build26.py before the next experiment')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--check',action='store_true')
    p.add_argument('--verify',action='store_true')
    a=p.parse_args()
    guard(a.verify)
    if not a.verify:
        src=render()
        print('Separate history repair renderer:',len(src),'files')
        if not a.check:
            pr.available()
            with f.exclusive(OUT):
                build25.builder.BASE=BASE
                build25.builder.build(src,2)
                guard()
