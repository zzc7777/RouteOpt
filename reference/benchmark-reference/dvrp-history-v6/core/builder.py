"""Build the selected research arms on the pinned stage solver, outside production.

Run with --check to render and verify sources only. This does not invoke CMake.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sys

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[3]
BASE=ROOT/'build/hp22-core'
V4=ROOT/'reference/benchmark-reference/dvrp-history-v4'
if Path(os.environ.get('R18_PROJECT',ROOT)).resolve()!=ROOT:
    raise ValueError('mismatched project')
sys.path.insert(0,str(V4/'src'))
import build20
up=build20.b.b

def render():
    source=build20.render()
    hashes={k:up.sha(v) for k,v in source.items()}
    expected='e39f672756bdc49c1416df3504e482694a4501afec884140b2cfc85cb9565e9b'
    digest=hashlib.sha256(json.dumps(hashes,sort_keys=True).encode()).hexdigest()
    previous=ROOT/'build/hp20/digests.json'
    if digest!=expected or (previous.is_file() and hashes!=json.loads(previous.read_bytes())):
        raise ValueError('unexpected base kernel')
    for name in ('graph.inc','cover.inc','controls.inc','selection.inc'):
        if name in source:raise ValueError(name)
        source[name]=(HERE/name).read_bytes()
    def place(file,old,new):
        s=source[file].decode().replace('\r\n','\n')
        if s.count(old)!=1:raise ValueError((file,old))
        source[file]=s.replace(old,new).encode()

    app='x/frozen/application/dvrp/src/'
    place('x/ports.hpp','extern thread_local bool root;','''extern thread_local bool root;
namespace Arc22::Gate22 {const unsigned char* source(int,PricingLevel);}
namespace Admission22 {
    extern thread_local bool enabled,rows;
    void select(const StageData&,const PricingResult&,bool,std::vector<PricedRoute>&);
}''')
    net='x/net.hpp'
    place(net,'thread_local Mask mask;','''thread_local Mask mask;
thread_local size_t light22{},heavy22{};''')
    place(net,'    ++w.z.touched;','''    ++w.z.touched;
    if(l==PricingLevel::Light)++light22;
    else if(l==PricingLevel::Heavy)++heavy22;''')
    logic='x/logic.hpp'
    place(logic,'#include "../shift19.inc"','''#include "../shift19.inc"
#include "../graph.inc"
#include "../selection.inc"''')
    place(logic,'    Shift19::init();','''    Shift19::init();
    Arc22::init();
    Admission22::init();''')
    place(logic,'    Shift19::reset();','''    Shift19::reset();
    Arc22::reset();light22=heavy22=0;
    Admission22::status={};''')
    place(logic,'    Shift19::report(s);','''    Shift19::report(s);
    report22(s);''')
    place(logic,'        prepare(d,*lp.duals);Early9::build(d,lp,late,exact);','''        if(!Arc22::mode.empty()&&w.fresh.size()==1)Arc22::graph(d,*lp.duals);
        else prepare(d,*lp.duals);
        Early9::build(d,lp,late,exact);''')
    place(logic,'        nextBatch(d,rmp,lp,routes,direct);',
                '        Arc22::supply(d,rmp,lp,routes,direct);')

    # Optional start-specific masks are confined to heuristic pricing.
    place(app+'pricing/include/pricing_internal.hpp','        const unsigned char* memoryMask{};',
        '''        const unsigned char* memoryMask{};
        const unsigned char* anchorMask22{};''')
    price=app+'pricing/src/labeling_common.cpp'
    place(price,'            memoryMask=MemoryExperiment::graph(p.stage,b.options.level);',
        '''            memoryMask=MemoryExperiment::graph(p.stage,b.options.level);
        if(memoryMask&&b.options.level!=PricingLevel::Exact)
            anchorMask22=MemoryExperiment::Arc22::Gate22::source(k.startKey,b.options.level);''')
    place(price,'        if(to<=data.n() && bannedCustomers.test(to))return false;',
        '''        if(anchorMask22 && !from && !anchorMask22[to])return false;
        if(to<=data.n() && bannedCustomers.test(to))return false;''')

    # The original pricing result remains unchanged for proofs and accounting.
    # Select only where the original code is about to insert known negatives.
    cg=app+'column_generation/src/root_cg_controller.cpp'
    place(cg,'                    for (const auto& c:p.candidates) routes.push_back(c.route);',
        '''                    std::vector<PricedRoute> packet;
                    if(MemoryExperiment::Admission22::enabled&&mode==DVRP_NodeSolver::Mode::Full&&
                       lp.phase==RmpPhase::Cost&&!lp.relaxCapacity&&!lp.softBoxActive&&lp.artificialSum&&
                       *lp.artificialSum<=TOLERANCE&&lp.duals&&!lp.duals->heuristicOnly&&!p.heuristicOnly&&
                       !ngProgress.saved&&!cutAwaitingValidation&&!afterRetirement&&
                       (!cutRepricing||MemoryExperiment::Admission22::rows))
                        MemoryExperiment::Admission22::select(*result.data,p,cutRepricing,packet);
                    const auto& incoming=packet.empty()?p.candidates:packet;
                    for (const auto& c:incoming) routes.push_back(c.route);''')
    place(cg,'require(ids.size()==p.candidates.size(),"added column ID count mismatch");',
              'require(ids.size()==incoming.size(),"added column ID count mismatch");')
    place(cg,'near(rmp.columns().at(ids[i]).cost,p.candidates[i].cost)',
              'near(rmp.columns().at(ids[i]).cost,incoming[i].cost)')
    return source

def build(source,jobs):
    flag=BASE/'isolated.sha'
    if BASE.resolve()!=BASE or (BASE.exists() and (not flag.is_file() or flag.read_text()!=up.ZIP_SHA)):
        raise ValueError('foreign or redirected build folder')
    up.put(flag,up.ZIP_SHA.encode())
    # Only replace files we created; a failed C++ build can be retried.
    prior=BASE/'rendered.json'
    old=json.loads(prior.read_bytes()) if prior.exists() else {}
    hashes={k:up.sha(v) for k,v in source.items()}
    for name in source:
        where=BASE/name
        if where.resolve()!=where or BASE not in where.parents:raise ValueError(name)
        if where.exists() and up.sha(where.read_bytes()) not in {hashes[name],old.get(name)}:
            raise RuntimeError('refusing to overwrite local change '+str(where))
    for name,data in source.items():up.put(BASE/name,data,allowed=True)
    up.put(prior,json.dumps(hashes,sort_keys=True,indent=2).encode(),allowed=True)
    up.build(BASE,os.environ.get('CPLEX_ROOT','D:/Applications/Development Tools/CPLEX_Studio221/cplex'),jobs)
    binary=BASE/'x/b/Release/dvrp_solve.exe'
    hashes['binary']=hashlib.sha256(binary.read_bytes()).hexdigest()
    up.put(BASE/'digests.json',json.dumps(hashes,sort_keys=True,indent=2).encode(),allowed=True)
    print(binary,hashes['binary'])

if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('--jobs',type=int,choices=(1,2,3,4),default=2)
    p.add_argument('--check',action='store_true')
    a=p.parse_args()
    files=render()
    print('Verified source archive and rendered',len(files),'files',flush=True)
    if not a.check:build(files,a.jobs)
