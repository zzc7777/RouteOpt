// Independent bounded-walk oracle: no production memory replay, arc compiler or dominance.
#pragma once
#include "../branching/arc_variant_oracle.hpp"
#include "ng_route.hpp"
#include "optimization_data.hpp"
#include <functional>
namespace NgOracle {
using namespace ArcOracle;
inline double distance(Location a,Location b) {
    double x=a.x-b.x,y=a.y-b.y;
    return std::floor(10*(std::sqrt(static_cast<float>(x*x+y*y))+1e-6))/10;
}
inline bool allowedWalk(const StageRoute& r,const NgState& ng,const BranchContext& c) {
    const auto& seq=r.customerSequence;if(seq.size()>ng.data->stage.customers.size())return false;
    // A repeated i is forbidden exactly when ALL intermediate neighborhoods retain i.
    for(std::size_t b=0;b<seq.size();++b)for(std::size_t a=0;a<b;++a)if(seq[a]==seq[b]) {
        bool remembered=true;
        for(std::size_t j=a+1;j<b;++j)
            remembered=remembered && ng.neighborhoods.at(ng.data->index.at(seq[j])).test(ng.data->index.at(seq[a]));
        if(remembered)return false;
    }
    for(const auto& d:c.decisions){const auto& a=std::get<ArcDecision>(d);if(!a.use && coefficient(r,a,c.strategy))return false;}
    return true;
}
inline std::vector<EnumeratedRoute> walks(const NgState& ng,const BranchContext& ctx) {
    const auto& s=ng.data->stage;check(s.customers.size()<=6,"oracle size guard");
    std::vector<EnumeratedRoute> out;auto starts=s.externalStarts;starts.push_back(s.originStart);
    for(const auto& k:starts) {
        StageRoute r{k.startKey,{}};
        std::function<void(Location,double,double,double)> dfs=[&](Location pos,double time,double load,double cost) {
            const double back=distance(pos,s.returnDepot.location);
            if((k.startKey || !r.customerSequence.empty()) && time+back<=s.returnDepot.deadline+1e-6)
                out.push_back({r,cost+back});
            if(r.customerSequence.size()==s.customers.size())return;
            for(const auto& x:s.customers) {
                const double d=distance(pos,x.location),t=std::max(time+d,x.readyTime),q=load+x.demand;
                if(q>k.remainingCapacity+1e-6 || t>x.dueDate+1e-6)continue;
                r.customerSequence.push_back(x.id);
                if(allowedWalk(r,ng,BranchContext{}))dfs(x.location,t+x.serviceTime,q,cost+d);
                r.customerSequence.pop_back();
            }
        };
        // Prefix checking of 0-side RETURN arcs must wait until completion.
        // Generate with memory only, then independently filter full routes below.
        BranchContext empty;
        dfs(k.location,k.startTime,0,0);
    }
    out.erase(std::remove_if(out.begin(),out.end(),[&](const auto& r){return !allowedWalk(r.route,ng,ctx);}),out.end());
    return out;
}
inline double rc(const EnumeratedRoute& r,const RmpDuals& d) {
    double value=d.phase==RmpPhase::Cost?r.cost:0;
    for(int id:r.route.customerSequence)value-=d.customers.at(id);
    if(r.route.startKey)value-=d.externalStarts.at(r.route.startKey);
    for(const auto& [a,y]:d.branches)value-=coefficient(r.route,{a,true},d.context.strategy)*y;
    return value;
}
}
