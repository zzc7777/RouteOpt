/* RouteOpt DVRP, GPL-3.0. Multi-start boundary for the internal-set RCC. */
#include "cut_controller.hpp"
#include "rcc_controller.hpp"
#include "lm_src_controller.hpp"
#include "mixed_r1c.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include "route_opt_macro.hpp"
namespace RouteOpt::Application::DVRP {
namespace {
void require(bool ok,const char* why) {if(!ok)throw std::invalid_argument(std::string("DVRP cuts: ")+why);}
// Lookup by immutable stage start key, never by location or externalStarts position.
template<class T> void validateStarts(const std::map<int,T>& rules,const StageData& data) {
    require(rules.size()==1+data.stage.externalStarts.size() &&
        rules.contains(data.stage.originStart.startKey),"incomplete lm start map");
    for(const auto& start:data.stage.externalStarts)
        require(rules.contains(start.startKey),"missing external lm start");
}
void validateLm(const Cuts::CutDefinition& c,const StageData& data) {
    if(!c.byStart.empty())validateStarts(c.byStart,data);
    if(c.mixed())require(!c.byStart.empty(),"mixed R1C requires per-start node memory");
    Rank1Cuts::validate(c,data.n());
}
// True for an unchanged rule as well. Ordinary separation may only add entries;
// changing a mode or removing an entry needs a dedicated transaction.
bool containsMemory(const Cuts::CutDefinition& large,const Cuts::CutDefinition& small) {
    auto includes=[](const auto& a,const auto& b) {
        return a.memoryMode==b.memoryMode &&
            std::includes(a.memory.begin(),a.memory.end(),b.memory.begin(),b.memory.end()) &&
            std::includes(a.arcMemory.begin(),a.arcMemory.end(),b.arcMemory.begin(),b.arcMemory.end());
    };
    if(large.byStart.size()!=small.byStart.size() || !includes(large,small))return false;
    for(const auto& [key,m]:small.byStart)
        if(!large.byStart.contains(key) || !includes(large.byStart.at(key),m))return false;
    return true;
}
bool sameMemory(const Cuts::CutDefinition& a,const Cuts::CutDefinition& b) {
    return a.memoryMode==b.memoryMode && a.memory==b.memory &&
        a.arcMemory==b.arcMemory && a.byStart==b.byStart;
}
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
    require(s.revision>0,"invalid cut revision");
    std::set<Cuts::CutId> ids;std::set<std::pair<Cuts::CutFamily,std::vector<int>>> keys;
    for(const auto& c:s.definitions) {
        require(c.family==Cuts::CutFamily::Rcc || c.family==Cuts::CutFamily::LmSrc,"unsupported cut family");
        require(c.id>0 && ids.insert(c.id).second,"invalid/duplicate cut ID");
        require(!c.customers.empty() && std::is_sorted(c.customers.begin(),c.customers.end())
            && std::adjacent_find(c.customers.begin(),c.customers.end())==c.customers.end(),"noncanonical customer set");
        require(keys.emplace(c.family,c.family==Cuts::CutFamily::LmSrc?Rank1Cuts::key(c):c.customers).second,"duplicate cut definition");
        if(c.family==Cuts::CutFamily::Rcc)require(!c.mixed() && c.byStart.empty() && c.memory.empty() && c.arcMemory.empty() &&
            c.memoryMode==Cuts::LmMemoryMode::Node && c.rhs==rhs(data,c.customers),"RCC RHS/memory invalid");
        else validateLm(c,data);
    }
}
std::shared_ptr<const CutState> removeCuts(std::shared_ptr<const StageData> data,
    std::shared_ptr<const CutState> previous,std::span<const Cuts::CutId> ids) {
    require(bool(data),"null stage data");
    if(previous)validateCutState(*previous,*data);
    if(ids.empty())return previous;
    require(bool(previous),"cannot retire cuts from a null state");
    const std::set<Cuts::CutId> removed(ids.begin(),ids.end());
    require(removed.size()==ids.size(),"duplicate retired cut ID");
    for(auto id:removed)require(std::any_of(previous->definitions.begin(),previous->definitions.end(),
        [&](const auto& c){return c.id==id && !c.requiredForFeasibility;}),"unknown or required feasibility cut ID");
    if(previous->revision==std::numeric_limits<std::size_t>::max())throw std::overflow_error("cut revision exhausted");
    auto next=std::make_shared<CutState>();next->data=std::move(data);next->revision=previous->revision+1;
    for(const auto& c:previous->definitions)if(!removed.contains(c.id))next->definitions.push_back(c);
    return next;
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
    for(const auto& c:next.definitions) {if(c.family==Cuts::CutFamily::Rcc)keys.insert(c.customers);require(c.id<nextId,"cut ID counter is stale");}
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
        const int value=cutCoefficient(c,local,route.startKey);
        if(value)out.emplace_back(c.id,value);
    }
    return out;
}
int cutCoefficient(const Cuts::CutDefinition& c,std::span<const int> local) {
    require(c.byStart.empty() && !c.mixed(),"per-start cut requires the route start key");
    return cutCoefficient(c,local,0);
}
int cutCoefficient(const Cuts::CutDefinition& c,std::span<const int> local,int startKey) {
    if(c.family==Cuts::CutFamily::Rcc)return RCCs::internalCoefficient(c,local);
    if(c.family==Cuts::CutFamily::LmSrc)return Rank1Cuts::coefficient(c,local,startKey);
    throw std::invalid_argument("unknown cut family");
}
namespace {
// Conversion always builds one projected rule per cut; only publish after the
// entire transaction (including all saved LP supports) has succeeded.
std::shared_ptr<CutState> conversionSnapshot(const CutState& previous,std::optional<int> startKey) {
    auto next=std::make_shared<CutState>(previous);
    for(auto& c:next->definitions)if(c.family==Cuts::CutFamily::LmSrc && !c.mixed()) {
        require(startKey.has_value()==!c.byStart.empty(),"lm conversion scope mismatch");
        if(startKey) {
            require(c.byStart.contains(*startKey),"unknown lm conversion start");
            c=c.forStart(*startKey);
        }
    }
    return next;
}
std::shared_ptr<const CutState> finishConversion(const CutState& previous,std::shared_ptr<CutState> next,
    std::optional<int> startKey,bool haveSupport,Cuts::SeparationWork& work) {
    if(startKey)for(std::size_t i=0;i<next->definitions.size();++i) {
        auto& c=next->definitions[i];
        if(c.family!=Cuts::CutFamily::LmSrc || c.mixed())continue;
        // The same initialization as for a new scoped arc rule with no support:
        // a direct return alone supplies no information about customer edges.
        if(!haveSupport && previous.definitions[i].byStart.at(*startKey).memoryMode==Cuts::LmMemoryMode::Node)
            for(int u:c.customers)for(int v:c.customers)if(u<v)c.arcMemory.emplace_back(u,v);
        Cuts::LmMemory m{c.memoryMode,std::move(c.memory),std::move(c.arcMemory)};
        c=previous.definitions[i];
        c.byStart.at(*startKey)=std::move(m);
    }
    require(next->revision<std::numeric_limits<std::size_t>::max(),"cut revision exhausted");
    ++next->revision;
    validateCutState(*next,*previous.data);work.check();return next;
}
}
std::shared_ptr<const CutState> convertLmSrcToArc(const std::shared_ptr<const StageData>& data,
    std::shared_ptr<const CutState> previous,std::span<const StageRoute> support,const Cuts::SeparationBudget& budget,
    std::optional<int> startKey) {
    require(bool(data),"null conversion stage");
    if(!previous)return previous;
    validateCutState(*previous,*data);
    Cuts::SeparationWork work{budget};
    bool haveSupport=false;
    std::vector<std::vector<int>> local;local.reserve(support.size());
    for(const auto& route:support) {
        work.check();
        if(startKey && route.startKey!=*startKey) {
            require(route.startKey==data->stage.originStart.startKey ||
                std::any_of(data->stage.externalStarts.begin(),data->stage.externalStarts.end(),
                    [&](const auto& start){return start.startKey==route.startKey;}),"unknown start in conversion support");
            continue;
        }
        haveSupport|=!route.customerSequence.empty();
        auto& seq=local.emplace_back();seq.reserve(route.customerSequence.size());
        for(int id:route.customerSequence){work.check();seq.push_back(data->index.at(id));}
    }
    std::vector<Cuts::CutColumnView> views;views.reserve(local.size());
    for(const auto& seq:local)views.push_back({seq,1.});
    auto next=conversionSnapshot(*previous,startKey);bool changed=false;
    for(auto& c:next->definitions)if(c.family==Cuts::CutFamily::LmSrc && !c.mixed() && c.memoryMode==Cuts::LmMemoryMode::Node) {
        const auto old=c;c.memoryMode=Cuts::LmMemoryMode::Arc;c.memory.clear();
        c.arcMemory=Rank1Cuts::buildArcMemory(c,{},views,0,work);
        Rank1Cuts::validate(c,data->n());
        for(const auto& seq:local) {
            work.check();
            // The builder preserves the full-SRC coefficient on retained support,
            // hence cannot lose an old limited-memory carry on that support.
            require(Rank1Cuts::coefficient(c,seq)>=Rank1Cuts::coefficient(old,seq),"arc conversion lost a support coefficient");
        }
        changed=true;
    }
    if(!changed)return previous;
    return finishConversion(*previous,std::move(next),startKey,haveSupport,work);
}
std::shared_ptr<const CutState> convertLmSrcHistoryToArc(const std::shared_ptr<const StageData>& data,
    std::shared_ptr<const CutState> previous,const std::deque<std::vector<StageRoute>>& support,
    const Cuts::SeparationBudget& budget,std::optional<int> startKey) {
    require(bool(data),"null conversion stage");
    if(!previous)return previous;
    validateCutState(*previous,*data);
    // RouteOpt rank1_separation_controller.cpp::convert2ArcMemory: start
    // afresh, then solve one minimum-memory problem per historical LP and cut.
    // Do not apply the ARC discovery filter to saved NODE support.
    Cuts::SeparationWork work{budget};
    try {
        work.check();
        auto next=conversionSnapshot(*previous,startKey);
        std::vector<Cuts::CutDefinition*> converted;
        for(auto& c:next->definitions)if(c.family==Cuts::CutFamily::LmSrc && !c.mixed() && c.memoryMode==Cuts::LmMemoryMode::Node) {
            c.memoryMode=Cuts::LmMemoryMode::Arc;c.memory.clear();
            converted.push_back(&c);
        }
        if(converted.empty() || support.empty())return previous;
        std::set<int> starts{data->stage.originStart.startKey};
        for(const auto& start:data->stage.externalStarts)starts.insert(start.startKey);
        bool haveSupport=false;
        for(const auto& batch:support) {
            work.check();
            std::vector<std::vector<int>> local;local.reserve(batch.size());
            std::vector<Cuts::CutColumnView> columns;columns.reserve(batch.size());
            for(const auto& route:batch) {
                work.check();
                require(starts.contains(route.startKey),"unknown start in conversion history");
                if(startKey && route.startKey!=*startKey)continue;
                haveSupport|=!route.customerSequence.empty();
                auto& seq=local.emplace_back();seq.reserve(route.customerSequence.size());
                for(int id:route.customerSequence){work.check();seq.push_back(data->index.at(id));}
                columns.push_back({seq,1.,route.startKey}); // Only order and membership matter here.
            }
            for(auto* cut:converted)
                if(!Rank1Cuts::extendArcMemory(*cut,columns,work))return previous;
        }
        return finishConversion(*previous,std::move(next),startKey,haveSupport,work);
    } catch(const Cuts::SeparationStop& stop) {
        if(stop.status==Cuts::SeparationStatus::SoftLimit)return previous;
        throw;
    }
}
std::shared_ptr<const CutState> appendLmSrcCuts(std::shared_ptr<const StageData> data,
    std::shared_ptr<const CutState> previous,const std::vector<Cuts::LmSrcSpec>& specs,Cuts::CutId& nextId) {
    require(bool(data),"null lm stage data");if(previous)validateCutState(*previous,*data);
    if(specs.empty())return previous;
    CutState next;next.data=data;if(previous)next=*previous;
    require(nextId>0,"cut ID counter starts at 1");
    for(const auto& c:next.definitions)require(c.id<nextId,"stale cut ID counter");
    auto local=[&](const std::vector<int>& original){std::vector<int> ids;
        for(int id:original){auto it=data->index.find(id);require(it!=data->index.end(),"unknown lm customer ID");ids.push_back(it->second);}
        std::sort(ids.begin(),ids.end());require(std::adjacent_find(ids.begin(),ids.end())==ids.end(),"duplicate lm customer ID");return ids;};
    auto localRule=[&](const auto& source,auto& rule) {
        rule.memoryMode=source.memoryMode;
        rule.memory=local(source.memory);
        for(auto [from,to]:source.arcMemory) {
            auto a=data->index.find(from),b=data->index.find(to);
            require(a!=data->index.end() && b!=data->index.end(),"unknown arc memory customer ID");
            rule.arcMemory.emplace_back(std::min(a->second,b->second),std::max(a->second,b->second));
        }
        auto& edges=rule.arcMemory;
        std::sort(edges.begin(),edges.end());
        require(std::adjacent_find(edges.begin(),edges.end())==edges.end(),"duplicate arc memory connection");
    };
    bool changed=false;
    auto mergeRule=[&](auto& dest,const auto& source) {
        require(dest.memoryMode==source.memoryMode,"manual memory mode replacement requires a separate transaction");
        auto merge=[&]<class T>(std::vector<T>& a,const std::vector<T>& b) {
            std::vector<T> joined;
            std::set_union(a.begin(),a.end(),b.begin(),b.end(),std::back_inserter(joined));
            if(joined!=a){a=std::move(joined);changed=true;}
        };
        if(dest.memoryMode==Cuts::LmMemoryMode::Arc)merge(dest.arcMemory,source.arcMemory);
        else merge(dest.memory,source.memory);
    };
    for(const auto& s:specs) {
        require(s.multipliers.empty() || s.multipliers.size()==s.customers.size(),"misaligned lm multipliers");
        std::vector<std::pair<int,int>> assigned;
        for(std::size_t j=0;j<s.customers.size();++j){auto it=data->index.find(s.customers[j]);
            require(it!=data->index.end(),"unknown lm customer ID");assigned.emplace_back(it->second,s.multipliers.empty()?1:s.multipliers[j]);}
        std::sort(assigned.begin(),assigned.end());
        Cuts::CutDefinition c;c.family=Cuts::CutFamily::LmSrc;c.denominator=s.denominator;
        localRule(s,c);
        for(const auto& [k,m]:s.byStart)localRule(m,c.byStart[k]);
        long long total=0;for(const auto& [id,weight]:assigned){c.customers.push_back(id);c.multipliers.push_back(weight);total+=weight;}
        c.vehicleWeights=s.vehicleWeights;
        for(const auto& [k,w]:c.vehicleWeights)total+=w;
        require(s.denominator>0 && total>=0 && total<=std::numeric_limits<int>::max(),"invalid lm multiplier sum/denominator");
        c.rhs=int(total/s.denominator);
        if(std::all_of(c.multipliers.begin(),c.multipliers.end(),[](int x){return x==1;}))c.multipliers.clear();
        validateLm(c,*data);
        const auto identity=Rank1Cuts::key(c);
        auto found=std::find_if(next.definitions.begin(),next.definitions.end(),[&](const auto& d){return d.family==c.family && Rank1Cuts::key(d)==identity;});
        if(found!=next.definitions.end()) {
            require(c.byStart.empty()==found->byStart.empty(),"manual memory scope replacement");
            if(c.byStart.empty())mergeRule(*found,c);
            else for(const auto& [k,m]:c.byStart)mergeRule(found->byStart.at(k),m);
        } else {
            if(nextId==std::numeric_limits<Cuts::CutId>::max())throw std::overflow_error("cut ID exhausted");
            c.id=nextId++;next.definitions.push_back(std::move(c));changed=true;
        }
    }
    if(!changed)return previous;
    if(next.revision==std::numeric_limits<std::size_t>::max())throw std::overflow_error("cut revision exhausted");
    ++next.revision;return std::make_shared<const CutState>(std::move(next));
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
namespace {
using InputBuffer=CutRoundInput::Prepared;
InputBuffer separationInput(const StageData& data,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,Cuts::SeparationWork& work) {
    require(!lp.softBoxActive && lp.status==RmpLpStatus::OptimalRmp && lp.phase==RmpPhase::Cost && lp.artificialSum &&
        *lp.artificialSum>=0 && *lp.artificialSum<=TOLERANCE && lp.duals && lp.objective,
        "separator requires verified real-route Cost LP");
    require(lp.stageId==data.stage.stageId && lp.lambda.size()==columns.size(),"separator snapshot size/stage mismatch");
    require(lp.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
    require(lp.context==normalizeBranches(data.stage,lp.context),"separator noncanonical context");
    require(lp.duals->modelRevision==lp.modelRevision && lp.duals->stageId==lp.stageId && lp.duals->phase==lp.phase &&
        lp.duals->context==lp.context && lp.duals->stamp==lp.stamp && lp.duals->ng==lp.ng,"separator stale dual");
    validateCutDuals(lp.cuts,*lp.duals);
    if(lp.cuts)validateCutState(*lp.cuts,data);
    if(lp.ng)validateNgState(*lp.ng,data);
    require(lp.stamp.cutRevision==(lp.cuts?lp.cuts->revision:0) && lp.stamp.ngRevision==(lp.ng?lp.ng->revision:0),"separator stale domain");
    InputBuffer input;auto& local=input.local;local.reserve(columns.size());
    std::vector<long double> coverage(data.n(),0);
    std::map<int,long double> external;for(const auto& k:data.stage.externalStarts)external[k.startKey]=0;
    long double objective=0;
    for(std::size_t j=0;j<columns.size();++j) {
        work.check();const auto& c=columns[j];const auto& r=c.route;const double w=lp.lambda[j];
        require(c.id==j && std::isfinite(w) && w>=-TOLERANCE,"invalid real-column ID/weight");
        require(lp.ng?ngRouteAllowed(r,*lp.ng,lp.context):routeAllowed(r,lp.context),"separator route violates domain");
        const StartSpec* k=&data.stage.originStart;
        if(r.startKey){auto it=std::find_if(data.stage.externalStarts.begin(),data.stage.externalStarts.end(),[&](const auto& v){return v.startKey==r.startKey;});
            require(it!=data.stage.externalStarts.end(),"unknown route start");k=&*it;external.at(r.startKey)+=w;}
        require(r.startKey || !r.customerSequence.empty(),"empty origin route");
        require(r.customerSequence.size()<=static_cast<std::size_t>(data.n()),"route exceeds finite pricing domain");
        double time=k->startTime,load=0,cost=0;Location previous=k->location;std::set<int> seen;local.emplace_back();
        local.back().reserve(r.customerSequence.size());
        if(w!=0)input.nonzero.push_back(j);
        else if(!r.customerSequence.empty())input.zeroConnections+=r.customerSequence.size()-1;
        for(int id:r.customerSequence) {
            work.check();auto it=data.index.find(id);require(it!=data.index.end(),"unknown customer in LP column");
            require(lp.ng || seen.insert(id).second,"repeated elementary customer");
            const int i=it->second;local.back().push_back(i);coverage.at(i-1)+=w;
            const auto& customer=data.stage.customers.at(i-1);const double distance=routeOptDistance(previous,customer.location);
            cost+=distance;load+=customer.demand;time=std::max(time+distance,customer.readyTime);
            require(time<=customer.dueDate+TOLERANCE && (lp.relaxCapacity || load<=k->remainingCapacity+TOLERANCE),"infeasible LP column");
            time+=customer.serviceTime;previous=customer.location;
        }
        const auto last=routeOptDistance(previous,data.stage.returnDepot.location);cost+=last;time+=last;
        require(time<=data.stage.returnDepot.deadline+TOLERANCE && std::isfinite(cost) && std::isfinite(c.cost) && std::abs(cost-c.cost)<=TOLERANCE*std::max(1.,cost),"stale LP column cost/return");
        objective+=static_cast<long double>(w)*cost;
    }
    for(auto x:coverage)require(std::abs(x-1)<=TOLERANCE,"customer coverage not satisfied");
    for(auto [key,x]:external)require(std::abs(x-1)<=TOLERANCE,"external route equality not satisfied");
    require(std::isfinite(*lp.objective) && std::abs(objective-*lp.objective)<=TOLERANCE*std::max(1.,std::abs(*lp.objective)),"LP objective/columns mismatch");
    if(lp.ng)for(const auto& a:ngBranchRows(lp.context)) {
        long double value=0;
        work.charge(columns.size()-input.nonzero.size());
        for(auto j:input.nonzero){work.check();for(const auto& arc:routeBranchArcs(columns[j].route,lp.context.strategy))if(arc==a)value+=lp.lambda[j];}
        require(std::abs(value-1)<=TOLERANCE,"branch equality not satisfied");
    }
    if(lp.cuts)for(const auto& cut:lp.cuts->definitions) {
        long double value=0;
        work.charge(local.size()-input.nonzero.size());
        for(auto j:input.nonzero){work.check();
            value+=static_cast<long double>(lp.lambda[j])*cutCoefficient(cut,local[j],columns[j].route.startKey);}
        require(value<=cut.rhs+TOLERANCE,"existing cut not satisfied");
    }
    return input;
}
const InputBuffer& verifiedInput(const std::shared_ptr<const CutRoundInput>& round,const StageData& data,
    const RmpLpResult& lp,std::span<const RmpColumn> columns,Cuts::SeparationWork& work,InputBuffer& scratch) {
    if(round)return round->verified(data,lp,columns,work);
    scratch=separationInput(data,lp,columns,work);
    return scratch;
}
template<class Batch>
void bindSource(Batch& out,const std::shared_ptr<const CutRoundInput>& round,const RmpLpResult& lp,
                std::span<const RmpColumn> columns,Cuts::SeparationWork& work) {
    if(round) {
        work.charge(columns.size());out.round=round;
    } else {
        out.sourceLp=lp;out.sourceColumns.reserve(columns.size());
        for(const auto& c:columns){work.check();out.sourceColumns.push_back(c);}
    }
    work.check();
}
template<class Batch>
void checkSource(const Batch& batch,const RmpLpResult& lp,std::span<const RmpColumn> columns,Cuts::SeparationWork& work) {
    if(batch.round) {
        // verified() below checks immutable object identity before any candidate is used.
        work.charge(columns.size());return;
    }
    const auto& old=batch.sourceLp;
    require(old.stageId==lp.stageId && old.modelRevision==lp.modelRevision && old.stamp==lp.stamp && old.context==lp.context &&
        old.ng==lp.ng && old.cuts==lp.cuts && old.lambda==lp.lambda && old.phase==lp.phase,"stale cut batch LP/domain");
    require(batch.sourceColumns.size()==columns.size() && lp.lambda.size()==columns.size(),"stale cut batch columns");
    for(std::size_t j=0;j<columns.size();++j) {
        work.check();const auto& a=batch.sourceColumns[j];const auto& b=columns[j];
        require(a.id==b.id && a.lpColumn==b.lpColumn && a.cost==b.cost && a.route.startKey==b.route.startKey &&
                a.route.customerSequence==b.route.customerSequence,"different cut batch columns");
    }
}
}
const CutRoundInput::Prepared& CutRoundInput::verified(const StageData& data,const RmpLpResult& source,
    std::span<const RmpColumn> routes,Cuts::SeparationWork& work) const {
    require(stage_.get()==&data && &source==&lp && routes.data()==columns.data() &&
            routes.size()==columns.size(),"cut input belongs to another LP or column pool");
    bool built=false;
    std::call_once(once_,[&] {
        const auto before=work.used;
        input_=separationInput(data,lp,columns,work); // A stopped attempt publishes nothing.
        preparationWork_=work.used-before;built=true;
    });
    if(!built)work.charge(preparationWork_);
    return input_;
}
RccCutBatch separateRccCuts(std::shared_ptr<const StageData> data,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,const Cuts::RccSeparationOptions& options,const Cuts::SeparationBudget& budget,
    std::shared_ptr<const CutRoundInput> round) {
    RccCutBatch result;Cuts::SeparationWork work{budget};const auto began=std::chrono::steady_clock::now();
    try {
        work.check();require(bool(data),"null separation data");
        InputBuffer scratch;
        const auto& input=verifiedInput(round,*data,lp,columns,work,scratch);
        const auto& local=input.local;
        std::size_t projected=0;
        std::vector<Cuts::CutColumnView> views;views.reserve(local.size());
        for(std::size_t j=0;j<local.size();++j){work.check();projected+=lp.lambda[j]<0;views.push_back({local[j],std::max(0.,lp.lambda[j])});}
        std::vector<double> demands;for(const auto& c:data->stage.customers)demands.push_back(c.demand);
        const std::span<const Cuts::CutDefinition> existing=lp.cuts?std::span<const Cuts::CutDefinition>(lp.cuts->definitions):std::span<const Cuts::CutDefinition>{};
        static_cast<Cuts::RccSeparationResult&>(result)=RCCs::separateRcc(demands,data->stage.originStart.remainingCapacity,views,existing,options,work);
        result.statistics.projectedWeights=projected;
        if(result.status==Cuts::SeparationStatus::Complete) {
            // Solver tolerances can produce -epsilon weights. Only the heuristic graph
            // uses their projection; every accepted violation uses ALL original weights.
            std::vector<Cuts::RccCandidate> verified;
            for(auto& candidate:result.candidates) {
                long double lhs=0;Cuts::CutDefinition cut{0,Cuts::CutFamily::Rcc,candidate.customers,candidate.rhs};
                work.charge(input.zeroConnections);
                for(auto j:input.nonzero) {
                    int count=0;
                    for(std::size_t i=1;i<local[j].size();++i){work.check();count+=RCCs::internalConnection(cut,local[j][i-1],local[j][i]);}
                    lhs+=static_cast<long double>(lp.lambda[j])*count;
                }
                candidate.violation=static_cast<double>(lhs-candidate.rhs);
                if(candidate.violation>options.violationTolerance)verified.push_back(std::move(candidate));else ++result.statistics.rejected;
            }
            result.candidates=std::move(verified);
            std::sort(result.candidates.begin(),result.candidates.end(),[](const auto& a,const auto& b){return a.violation!=b.violation?a.violation>b.violation:a.customers<b.customers;});
            result.data=data;result.options=options;
            bindSource(result,round,lp,columns,work);
        }
    } catch(const Cuts::SeparationStop& e) {result.status=e.status;result.message="RCC snapshot work interrupted";}
      catch(const std::bad_alloc&) {result.status=Cuts::SeparationStatus::ResourceLimit;result.message="RCC snapshot allocation failed";}
      catch(const std::exception& e) {result.status=Cuts::SeparationStatus::Error;result.message=e.what();}
    if(result.status!=Cuts::SeparationStatus::Complete){result.candidates.clear();result.sourceColumns.clear();result.data.reset();result.round.reset();}
    result.statistics.work=work.used;result.statistics.accepted=result.candidates.size();
    result.statistics.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();return result;
}
namespace {
struct CommitWorkReport {
    Cuts::SeparationWork& work; std::size_t* output;
    ~CommitWorkReport() {if(output)*output=work.used;}
};
}
std::shared_ptr<const CutState> commitRccBatch(const std::shared_ptr<const StageData>& data,
    const RccCutBatch& batch,const RmpLpResult& lp,std::span<const RmpColumn> columns,Cuts::CutId& nextId,const Cuts::SeparationBudget& budget,std::size_t* workUsed) {
    Cuts::SeparationWork work{budget};CommitWorkReport report{work,workUsed};work.check();
    require(data && batch.data==data && batch.status==Cuts::SeparationStatus::Complete,"unusable RCC batch");
    checkSource(batch,lp,columns,work);
    InputBuffer scratch;
    const auto& input=verifiedInput(batch.round,*data,lp,columns,work,scratch);
    const auto& local=input.local;
    const auto active=lp.cuts?std::count_if(lp.cuts->definitions.begin(),lp.cuts->definitions.end(),[](const auto& c){return c.family==Cuts::CutFamily::Rcc;}):0;
    require(active<=batch.options.maxActiveCuts && batch.candidates.size()<=batch.options.maxNewCuts && batch.candidates.size()<=batch.options.maxActiveCuts-active,"RCC batch quota exceeded");
    std::vector<std::vector<int>> sets;std::set<std::vector<int>> seen;
    if(lp.cuts)for(const auto& c:lp.cuts->definitions)if(c.family==Cuts::CutFamily::Rcc)seen.insert(c.customers);
    for(const auto& candidate:batch.candidates) {
        work.check();require(std::is_sorted(candidate.customers.begin(),candidate.customers.end()) &&
            std::adjacent_find(candidate.customers.begin(),candidate.customers.end())==candidate.customers.end() && seen.insert(candidate.customers).second,"noncanonical/duplicate RCC candidate");
        require(candidate.rhs==rhs(*data,candidate.customers),"candidate RHS changed");
        Cuts::CutDefinition cut{0,Cuts::CutFamily::Rcc,candidate.customers,candidate.rhs};long double lhs=0;
        work.charge(local.size()-input.nonzero.size());
        for(auto j:input.nonzero) {
            work.check();
            lhs+=static_cast<long double>(lp.lambda[j])*RCCs::internalCoefficient(cut,local[j]);
        }
        require(std::isfinite(batch.options.violationTolerance) && batch.options.violationTolerance>0 && lhs-cut.rhs>batch.options.violationTolerance,"candidate no longer violated");
        sets.emplace_back();for(int i:candidate.customers){work.check();sets.back().push_back(data->stage.customers.at(i-1).id);}
    }
    work.check();auto result=appendRccCuts(data,lp.cuts,sets,nextId);work.check();return result;
}
LmSrcCutBatch separateLmSrcCuts(std::shared_ptr<const StageData> data,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,const Cuts::LmSrcSeparationOptions& o,const Cuts::SeparationBudget& budget,
    std::shared_ptr<const CutRoundInput> round) {
    LmSrcCutBatch out;Cuts::SeparationWork work{budget};const auto began=std::chrono::steady_clock::now();
    try {
        work.check();require(bool(data),"null lm separation data");
        InputBuffer scratch;
        const auto& input=verifiedInput(round,*data,lp,columns,work,scratch);
        const auto& local=input.local;
        std::vector<Cuts::CutColumnView> views;views.reserve(local.size());
        for(std::size_t j=0;j<local.size();++j){work.check();views.push_back({local[j],lp.lambda[j],columns[j].route.startKey});}
        const auto existing=lp.cuts?std::span<const Cuts::CutDefinition>(lp.cuts->definitions):std::span<const Cuts::CutDefinition>{};
        // Bind owned provenance BEFORE discovery can consume its soft work allowance.
        out.data=data;out.options=o;
        require(!o.mixedR1c || o.perStart || data->stage.externalStarts.empty(),"mixed R1C requires per-start separation");
        if(o.perStart && !data->stage.externalStarts.empty()) {
            auto& modes=out.options.startModes;
            if(modes.empty()) {
                modes.emplace(data->stage.originStart.startKey,o.memoryMode);
                for(const auto& start:data->stage.externalStarts)modes.emplace(start.startKey,o.memoryMode);
            }
            validateStarts(modes,*data);
        } else require(o.startModes.empty(),"unexpected start modes in shared lm separation");
        bindSource(out,round,lp,columns,work);
        static_cast<Cuts::LmSrcSeparationResult&>(out)=Rank1Cuts::separate(data->n(),views,existing,out.options,work,&data->distances);
        if(std::chrono::steady_clock::now()>=budget.deadline)throw Cuts::SeparationStop{Cuts::SeparationStatus::TimeLimit};
    }catch(const Cuts::SeparationStop& e){out.status=e.status;out.message="lm snapshot interrupted";}
     catch(const std::bad_alloc&){out.status=Cuts::SeparationStatus::ResourceLimit;out.message="lm snapshot allocation failed";}
     catch(const std::exception& e){out.status=Cuts::SeparationStatus::Error;out.message=e.what();}
    if(!Cuts::usableLmBatch(out.status)){out.candidates.clear();out.sourceColumns.clear();out.data.reset();out.round.reset();}
    out.statistics.work=work.used;out.statistics.accepted=out.candidates.size();
    out.statistics.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();return out;
}
std::size_t estimateLmCommitWork(const RmpLpResult& lp,std::span<const RmpColumn> columns,
    std::size_t maxUpdates,std::size_t maxMemory,Cuts::SeparationWork& work,std::size_t* discoveryPreparation,
    std::size_t stateQuotaCustomerCount,std::size_t startCount) {
    const auto max=std::numeric_limits<std::size_t>::max();
    auto add=[&](std::size_t a,std::size_t b){return b>max-a?max:a+b;};
    auto mul=[&](std::size_t a,std::size_t b){return a && b>max/a?max:a*b;};
    work.check();require(lp.lambda.size()==columns.size() && startCount>0,"lm estimate columns/starts mismatch");
    std::size_t visits=0,nonzeroVisits=0;
    for(std::size_t j=0;j<columns.size();++j){work.check();const auto count=columns[j].route.customerSequence.size();
        visits=add(visits,count);if(lp.lambda[j]!=0)nonzeroVisits=add(nonzeroVisits,count);}
    const auto rows=add(lp.cuts?lp.cuts->definitions.size():0,lp.ng?ngBranchRows(lp.context).size():0);
    // commit: initial/final checks, provenance + input, existing rows, then
    // per candidate validation + NONZERO visits + original-ID conversion (base <= 5).
    auto total=add(3,add(mul(2,columns.size()),visits));
    total=add(total,mul(rows,columns.size()));
    // Wrapper input/views/provenance plus Rank1Cuts::separate input/index passes.
    // Kept separate from commit reserve so round slicing applies only to search.
    if(discoveryPreparation)*discoveryPreparation=add(3,add(add(mul(4,columns.size()),mul(2,visits)),
        add(mul(rows,columns.size()),lp.cuts?lp.cuts->definitions.size():0)));
    // A candidate is a single master row; only memory entries and state quotas
    // multiply by start count. Each nonzero route is still checked just once.
    total=add(total,mul(maxUpdates,add(6,add(nonzeroVisits,mul(maxMemory,startCount)))));
    if(startCount>1 && discoveryPreparation) {
        const auto checkedRules=mul(startCount,add(1,mul(stateQuotaCustomerCount?2:1,lp.cuts?lp.cuts->definitions.size():0)));
        *discoveryPreparation=add(*discoveryPreparation,add(checkedRules,columns.size()));
    }
    if(stateQuotaCustomerCount) {
        std::size_t oldStates=0,maxOldStates=0;
        if(lp.cuts)for(const auto& c:lp.cuts->definitions){work.check();if(c.family==Cuts::CutFamily::LmSrc){
            auto quotaWork=[&](const auto& m) {
                return add(c.customers.size(),add(mul(2,m.memory.size()),mul(3,m.arcMemory.size())));
            };
            std::size_t size=c.byStart.empty()?quotaWork(c):0;
            for(const auto& [key,m]:c.byStart)size=add(size,quotaWork(m));
            oldStates=add(oldStates,size);maxOldStates=std::max(maxOldStates,size);}}
        const auto added=mul(startCount,add(5,mul(3,maxMemory)));
        total=add(total,add(mul(startCount,stateQuotaCustomerCount),add(oldStates,mul(maxUpdates,add(maxOldStates,added)))));
        if(discoveryPreparation)*discoveryPreparation=add(*discoveryPreparation,oldStates);
    }
    return total;
}
std::shared_ptr<const CutState> commitLmSrcBatch(const std::shared_ptr<const StageData>& data,const LmSrcCutBatch& batch,
    const RmpLpResult& lp,std::span<const RmpColumn> columns,Cuts::CutId& nextId,const Cuts::SeparationBudget& budget,std::size_t* workUsed) {
    Cuts::SeparationWork work{budget};CommitWorkReport report{work,workUsed};work.check();
    require(data && batch.data==data && Cuts::usableLmBatch(batch.status),"unusable lm batch");
    require(batch.status!=Cuts::SeparationStatus::Partial || !batch.candidates.empty(),"empty Partial lm batch");
    checkSource(batch,lp,columns,work);
    InputBuffer scratch;
    const auto& input=verifiedInput(batch.round,*data,lp,columns,work,scratch);
    const auto& local=input.local;
    const auto& nonzero=input.nonzero;
    require(batch.candidates.size()<=batch.options.maxUpdates && std::isfinite(batch.options.violationTolerance) && batch.options.violationTolerance>0,"invalid lm batch options");
    std::map<std::vector<int>,const Cuts::CutDefinition*> previous;
    const bool scoped=batch.options.perStart && !data->stage.externalStarts.empty();
    if(scoped)validateStarts(batch.options.startModes,*data);
    else require(batch.options.startModes.empty(),"unexpected start modes in shared lm batch");
    if(lp.cuts)for(const auto& c:lp.cuts->definitions)if(c.family==Cuts::CutFamily::LmSrc) {
        require(!batch.options.mixedOnly || c.mixed(),"customer-only row in mixed-only history");
        require(scoped==!c.byStart.empty(),"lm batch changed memory scope");
        previous[Rank1Cuts::key(c)]=&c;
    }
    using Quota=std::map<int,std::vector<std::size_t>>;
    Quota beforeStates,afterStates;
    auto updateStates=[&](const Cuts::CutDefinition& c,Quota& states,bool remove) {
        // Independent commit-side quota replay; not the separator's selection state.
        auto update=[&](int key,const auto& rule) {
            auto& counts=states.at(key);
            std::set<int> vertices(c.customers.begin(),c.customers.end());
            for(int j:rule.memory){work.check();vertices.insert(j);}
            for(auto [i,j]:rule.arcMemory){work.check();vertices.insert(i);vertices.insert(j);}
            for(int j:vertices){work.check();if(remove){require(counts.at(j)>0,"lm state quota underflow");--counts[j];}else ++counts.at(j);}
        };
        if(c.byStart.empty())update(0,c);
        else for(const auto& [key,m]:c.byStart)update(key,m);
    };
    if(batch.options.maxStatesPerCustomer) {
        if(!scoped)beforeStates[0].resize(std::size_t(data->n())+1);
        else for(const auto& [key,mode]:batch.options.startModes)beforeStates[key].resize(std::size_t(data->n())+1);
        for(const auto& [key,c]:previous)updateStates(*c,beforeStates,false);
        afterStates=beforeStates;
    }
    auto verifyQuota=[&](const auto& rule) {
        require(rule.memory.size()<=batch.options.maxMemory && rule.arcMemory.size()<=batch.options.maxArcMemory,
            "lm candidate memory quota");
    };
    auto toOriginal=[&](const auto& rule,auto& spec) {
        spec.memoryMode=rule.memoryMode;
        for(int i:rule.memory){work.check();spec.memory.push_back(data->stage.customers.at(i-1).id);}
        for(auto [a,b]:rule.arcMemory){work.check();spec.arcMemory.emplace_back(data->stage.customers.at(a-1).id,data->stage.customers.at(b-1).id);}
    };
    std::size_t active=previous.size();std::set<std::vector<int>> seen;std::vector<Cuts::LmSrcSpec> specs;
    std::size_t mixedCount=0;
    for(const auto& candidate:batch.candidates) {
        work.check();const auto& c=candidate.definition;validateLm(c,*data);
        require(!batch.options.mixedOnly || c.mixed(),"customer-only candidate in mixed-only batch");
        const auto identity=Rank1Cuts::key(c);
        require(seen.insert(identity).second && scoped==!c.byStart.empty(),"duplicate lm candidate or wrong memory scope");
        if(!scoped)verifyQuota(c);
        else for(const auto& [key,m]:c.byStart)verifyQuota(m);
        auto found=previous.find(identity);
        if(found!=previous.end()) {const auto& oldCut=*found->second;
            require(c.id==oldCut.id && containsMemory(c,oldCut) && !sameMemory(c,oldCut),
                "lm separation update must grow memory without changing ID/mode");
        } else {
            require(c.id==0,"new lm candidate already has ID");
            for(const auto& [key,m]:c.byStart)require(m.memoryMode==(c.mixed()?Cuts::LmMemoryMode::Node:
                batch.options.startModes.at(key)),"unexpected lm start mode");
            ++active;
        }
        if(batch.options.maxStatesPerCustomer) {
            if(found!=previous.end())updateStates(*found->second,afterStates,true);
            updateStates(c,afterStates,false);
        }
        // Exact zeros contribute nothing to this linear sum. Preserve column order
        // and every tiny signed weight; do not trust the separator's cached violation.
        long double lhs=0;
        if(c.mixed())require(batch.options.mixedR1c && ++mixedCount<=batch.options.mixedMaxUpdates,
            "unexpected mixed R1C or mixed update quota exceeded");
        for(auto j:nonzero) {
            const int k=columns[j].route.startKey;
            const int value=Rank1Cuts::coefficient(c,local[j],k,work);
            if(c.mixed())require(value==Rank1Cuts::Mixed::fullCoefficient(c,local[j],k),
                "mixed R1C no longer preserves a nonzero column");
            lhs+=static_cast<long double>(lp.lambda[j])*value;
        }
        require(lhs-c.rhs>batch.options.violationTolerance,"lm candidate no longer violated");
        specs.emplace_back();for(int i:c.customers){work.check();specs.back().customers.push_back(data->stage.customers.at(i-1).id);}
        specs.back().multipliers=c.multipliers;specs.back().denominator=c.denominator;
        specs.back().vehicleWeights=c.vehicleWeights;
        if(!scoped)toOriginal(c,specs.back());
        else for(const auto& [key,m]:c.byStart)toOriginal(m,specs.back().byStart[key]);
    }
    require(active<=batch.options.maxActiveCuts,"lm active quota exceeded");
    for(const auto& [key,counts]:afterStates) {
        const auto& before=beforeStates.at(key);
        for(std::size_t j=1;j<counts.size();++j){work.check();
            require(counts[j]<=std::max(before[j],batch.options.maxStatesPerCustomer),"lm per-customer state quota exceeded");}
    }
    work.check();auto out=appendLmSrcCuts(data,lp.cuts,specs,nextId);work.check();return out;
}
std::shared_ptr<const CutState> reduceLmSrcMemory(const std::shared_ptr<const StageData>& data,
    const RmpLpResult& lp,std::span<const RmpColumn> columns,const Cuts::SeparationBudget& budget,std::size_t* workUsed) {
    Cuts::SeparationWork work{budget};CommitWorkReport report{work,workUsed};work.check();
    require(bool(data),"null memory reduction stage");
    const auto input=separationInput(*data,lp,columns,work);
    const auto& local=input.local;
    if(!lp.cuts)return lp.cuts;
    std::vector<Cuts::CutColumnView> views;
    for(std::size_t j=0;j<columns.size();++j){work.check();views.push_back({local[j],lp.lambda[j],columns[j].route.startKey});}
    auto next=std::make_shared<CutState>(*lp.cuts);bool changed=false;
    for(auto& c:next->definitions) {
        work.check();if(c.family!=Cuts::CutFamily::LmSrc)continue;
        const auto old=c;auto reduced=Rank1Cuts::reduceMemory(c,views,work);
        validateLm(reduced,*data);
        require(reduced.id==old.id && reduced.memoryMode==old.memoryMode && Rank1Cuts::key(reduced)==Rank1Cuts::key(old),
            "memory reduction changed cut identity");
        require(containsMemory(old,reduced),"memory reduction added an entry or changed a rule");
        // Independently replay every nonzero column; never reuse reducer's checkpoints.
        for(std::size_t j=0;j<local.size();++j)if(lp.lambda[j]!=0) {
            for(auto unused:local[j]){(void)unused;work.check();}
            const int key=columns[j].route.startKey;
            require(cutCoefficient(old,local[j],key)==cutCoefficient(reduced,local[j],key),"memory reduction lost a support coefficient");
        }
        changed|=!sameMemory(old,reduced);c=std::move(reduced);
    }
    work.check();if(!changed)return lp.cuts;
    require(next->revision<std::numeric_limits<std::size_t>::max(),"cut revision exhausted");
    ++next->revision;validateCutState(*next,*data);work.check();return next;
}
}
