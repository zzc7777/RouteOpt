// Rebuild only copies of selected mixed rows on exactly the same signed LP.
#pragma once
#include "mixed_r1c.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <stdexcept>
namespace RouteOpt::Application::DVRP::Trace {
inline void explain(const Cuts::CutDefinition& c,const Cuts::CutDefinition* inherited,
                    const std::vector<Cuts::CutColumnView>& views,const Cuts::LmSrcSeparationOptions& o) {
    static std::ofstream out(std::getenv("DVRP_TRACE_RESIDUE"));
    if(!out)throw std::runtime_error("diagnostic residue log unavailable");
    if(out.tellp()==0)out<<"candidate,update,base,vehicles,start,initial,actual,zero,added,removed\n";
    static std::size_t candidate{};
    ++candidate;
    auto seeded=c;
    seeded.byStart.clear();
    if(inherited)seeded.byStart=inherited->byStart;
    auto zero=seeded;
    zero.vehicleWeights.clear();
    Cuts::SeparationWork independent;
    independent.budget.maxWork=std::numeric_limits<std::size_t>::max();
    auto options=o;
    options.maxMemory=std::numeric_limits<std::size_t>::max();
    if(!Rank1Cuts::Mixed::growMemory(seeded,views,options,independent) ||
       !Rank1Cuts::Mixed::growMemory(zero,views,options,independent) || seeded.byStart!=c.byStart)
        throw std::runtime_error("selected memory reconstruction mismatch");
    for(const auto& [k,m]:seeded.byStart) {
        const auto& a=m.memory;
        const auto& b=zero.byStart.at(k).memory;
        std::size_t both=0;
        for(int j:a)both+=std::binary_search(b.begin(),b.end(),j);
        if(!c.initialNumerator(k) && a!=b)throw std::runtime_error("unexpected memory change for an unselected vehicle");
        out<<candidate<<','<<(inherited!=nullptr)<<','<<c.customers.size()<<','<<c.vehicleWeights.size()<<','
           <<k<<','<<c.initialNumerator(k)<<','<<a.size()<<','<<b.size()<<','<<a.size()-both<<','<<b.size()-both<<'\n';
    }
}
}
