/* RouteOpt DVRP, GPL-3.0. Multi-start boundary for the internal-set RCC. */
#include "cut_controller.hpp"
#include "rcc_controller.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
namespace RouteOpt::Application::DVRP {
namespace {
void require(bool ok,const char* why) {if(!ok)throw std::invalid_argument(std::string("DVRP cuts: ")+why);}
int rhs(const StageData& d,const std::vector<int>& local) {
    std::vector<double> demands;
    for(int i:local) {
        require(i>=1 && i<=d.n(),"cut contains a non-customer index");
        demands.push_back(d.stage.customers.at(i-1).demand);
    }
    return RCCs::internalRhs(demands,d.stage.originStart.remainingCapacity);
}
}
void validateCutState(const CutState& s,const StageData& data) {
    require(s.data.get()==&data,"cut belongs to another stage data object");
    require(s.revision>0 && !s.definitions.empty(),"invalid cut revision/empty state");
    std::set<Cuts::CutId> ids;std::set<std::vector<int>> keys;
    for(const auto& c:s.definitions) {
        require(c.family==Cuts::CutFamily::Rcc,"unsupported cut family");
        require(c.id>0 && ids.insert(c.id).second,"invalid/duplicate cut ID");
        require(!c.customers.empty() && std::is_sorted(c.customers.begin(),c.customers.end())
            && std::adjacent_find(c.customers.begin(),c.customers.end())==c.customers.end(),"noncanonical customer set");
        require(keys.insert(c.customers).second,"duplicate RCC definition");
        require(c.rhs==rhs(data,c.customers),"RCC RHS must be derived from standard capacity");
    }
}
std::shared_ptr<const CutState> appendRccCuts(std::shared_ptr<const StageData> data,
    std::shared_ptr<const CutState> previous,const std::vector<std::vector<int>>& sets,Cuts::CutId& nextId) {
    require(bool(data),"null stage data");
    if(previous)validateCutState(*previous,*data);
    if(sets.empty())return previous;
    CutState next;next.data=data;
    if(previous)next=*previous;
    require(nextId>0,"cut ID counter starts at 1");
    std::set<std::vector<int>> keys;
    for(const auto& c:next.definitions) {keys.insert(c.customers);require(c.id<nextId,"cut ID counter is stale");}
    for(const auto& original:sets) {
        std::vector<int> local;local.reserve(original.size());
        for(int id:original) {auto it=data->index.find(id);require(it!=data->index.end(),"unknown customer ID");local.push_back(it->second);}
        std::sort(local.begin(),local.end());
        require(std::adjacent_find(local.begin(),local.end())==local.end(),"repeated customer in RCC set");
        const auto value=rhs(*data,local);
        if(!keys.insert(local).second)continue;
        if(nextId==std::numeric_limits<Cuts::CutId>::max())throw std::overflow_error("cut ID exhausted");
        next.definitions.push_back({nextId++,Cuts::CutFamily::Rcc,std::move(local),value});
    }
    if(previous && next.definitions.size()==previous->definitions.size())return previous;
    if(next.revision==std::numeric_limits<std::size_t>::max())throw std::overflow_error("cut revision exhausted");
    ++next.revision;
    return std::make_shared<const CutState>(std::move(next));
}
std::vector<std::pair<Cuts::CutId,int>> evaluateCuts(const CutState& s,const StageRoute& route) {
    std::vector<int> local;local.reserve(route.customerSequence.size());
    for(int id:route.customerSequence)local.push_back(s.data->index.at(id));
    std::vector<std::pair<Cuts::CutId,int>> out;
    for(const auto& c:s.definitions) {
        const int value=RCCs::internalCoefficient(c,local);
        if(value)out.emplace_back(c.id,value);
    }
    return out;
}
void validateCutDuals(const std::shared_ptr<const CutState>& state,const RmpDuals& d) {
    require(state==d.cuts && d.stamp.cutRevision==(state?state->revision:0),"dual cut state/version mismatch");
    require(d.cutDuals.size()==(state?state->definitions.size():0),"cut dual count mismatch");
    if(state)for(const auto& c:state->definitions) {
        const auto it=d.cutDuals.find(c.id);
        // Do not discard small nonzero values. A positive <=-row dual is not dual feasible.
        require(it!=d.cutDuals.end() && std::isfinite(it->second) && it->second<=0,"missing/nonfinite/positive cut dual");
    }
}
}
