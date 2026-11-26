/* RouteOpt DVRP, GPL-3.0. Multi-start boundary for the internal-set RCC. */
#include "cut_controller.hpp"
#include "rcc_controller.hpp"
#include "lm_src_controller.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include "route_opt_macro.hpp"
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
    std::set<Cuts::CutId> ids;std::set<std::pair<Cuts::CutFamily,std::vector<int>>> keys;
    for(const auto& c:s.definitions) {
        require(c.family==Cuts::CutFamily::Rcc || c.family==Cuts::CutFamily::LmSrc,"unsupported cut family");
        require(c.id>0 && ids.insert(c.id).second,"invalid/duplicate cut ID");
        require(!c.customers.empty() && std::is_sorted(c.customers.begin(),c.customers.end())
            && std::adjacent_find(c.customers.begin(),c.customers.end())==c.customers.end(),"noncanonical customer set");
        require(keys.emplace(c.family,c.family==Cuts::CutFamily::LmSrc?Rank1Cuts::key(c):c.customers).second,"duplicate cut definition");
        if(c.family==Cuts::CutFamily::Rcc)require(c.memory.empty() && c.rhs==rhs(data,c.customers),"RCC RHS/memory invalid");
        else Rank1Cuts::validate(c,data.n());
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
        const int value=cutCoefficient(c,local);
        if(value)out.emplace_back(c.id,value);
    }
    return out;
}
int cutCoefficient(const Cuts::CutDefinition& c,std::span<const int> local) {
    if(c.family==Cuts::CutFamily::Rcc)return RCCs::internalCoefficient(c,local);
    if(c.family==Cuts::CutFamily::LmSrc)return Rank1Cuts::coefficient(c,local);
    throw std::invalid_argument("unknown cut family");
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
    bool changed=false;
    for(const auto& s:specs) {
        require(s.multipliers.empty() || s.multipliers.size()==s.customers.size(),"misaligned lm multipliers");
        std::vector<std::pair<int,int>> assigned;
        for(std::size_t j=0;j<s.customers.size();++j){auto it=data->index.find(s.customers[j]);
            require(it!=data->index.end(),"unknown lm customer ID");assigned.emplace_back(it->second,s.multipliers.empty()?1:s.multipliers[j]);}
        std::sort(assigned.begin(),assigned.end());
        Cuts::CutDefinition c;c.family=Cuts::CutFamily::LmSrc;c.memory=local(s.memory);c.denominator=s.denominator;
        long long total=0;for(const auto& [id,weight]:assigned){c.customers.push_back(id);c.multipliers.push_back(weight);total+=weight;}
        require(s.denominator>0 && total>=0 && total<=std::numeric_limits<int>::max(),"invalid lm multiplier sum/denominator");
        c.rhs=int(total/s.denominator);
        if(std::all_of(c.multipliers.begin(),c.multipliers.end(),[](int x){return x==1;}))c.multipliers.clear();
        Rank1Cuts::validate(c,data->n());
        const auto identity=Rank1Cuts::key(c);
        auto found=std::find_if(next.definitions.begin(),next.definitions.end(),[&](const auto& d){return d.family==c.family && Rank1Cuts::key(d)==identity;});
        if(found!=next.definitions.end()) {
            std::vector<int> joined;std::set_union(c.memory.begin(),c.memory.end(),found->memory.begin(),found->memory.end(),std::back_inserter(joined));
            if(joined!=found->memory){found->memory=std::move(joined);changed=true;}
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
std::vector<std::vector<int>> separationInput(const StageData& data,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,Cuts::SeparationWork& work) {
    require(lp.status==RmpLpStatus::OptimalRmp && lp.phase==RmpPhase::Cost && lp.artificialSum &&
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
    std::vector<std::vector<int>> local;std::vector<long double> coverage(data.n(),0);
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
        for(int id:r.customerSequence) {
            work.check();auto it=data.index.find(id);require(it!=data.index.end(),"unknown customer in LP column");
            require(lp.ng || seen.insert(id).second,"repeated elementary customer");
            const int i=it->second;local.back().push_back(i);coverage.at(i-1)+=w;
            const auto& customer=data.stage.customers.at(i-1);const double distance=routeOptDistance(previous,customer.location);
            cost+=distance;load+=customer.demand;time=std::max(time+distance,customer.readyTime);
            require(time<=customer.dueDate+TOLERANCE && load<=k->remainingCapacity+TOLERANCE,"infeasible LP column");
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
        for(std::size_t j=0;j<columns.size();++j){work.check();for(const auto& arc:routeBranchArcs(columns[j].route,lp.context.strategy))if(arc==a)value+=lp.lambda[j];}
        require(std::abs(value-1)<=TOLERANCE,"branch equality not satisfied");
    }
    if(lp.cuts)for(const auto& cut:lp.cuts->definitions) {
        long double value=0;
        for(std::size_t j=0;j<local.size();++j){work.check();value+=static_cast<long double>(lp.lambda[j])*cutCoefficient(cut,local[j]);}
        require(value<=cut.rhs+TOLERANCE,"existing cut not satisfied");
    }
    return local;
}
}
RccCutBatch separateRccCuts(std::shared_ptr<const StageData> data,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,const Cuts::RccSeparationOptions& options,const Cuts::SeparationBudget& budget) {
    RccCutBatch result;Cuts::SeparationWork work{budget};const auto began=std::chrono::steady_clock::now();
    try {
        work.check();require(bool(data),"null separation data");
        auto local=separationInput(*data,lp,columns,work);
        std::size_t projected=0;
        std::vector<Cuts::CutColumnView> views;for(std::size_t j=0;j<local.size();++j){work.check();projected+=lp.lambda[j]<0;views.push_back({local[j],std::max(0.,lp.lambda[j])});}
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
                for(std::size_t j=0;j<local.size();++j){int count=0;for(std::size_t i=1;i<local[j].size();++i){work.check();count+=RCCs::internalConnection(cut,local[j][i-1],local[j][i]);}lhs+=static_cast<long double>(lp.lambda[j])*count;}
                candidate.violation=static_cast<double>(lhs-candidate.rhs);
                if(candidate.violation>options.violationTolerance)verified.push_back(std::move(candidate));else ++result.statistics.rejected;
            }
            result.candidates=std::move(verified);
            std::sort(result.candidates.begin(),result.candidates.end(),[](const auto& a,const auto& b){return a.violation!=b.violation?a.violation>b.violation:a.customers<b.customers;});
            result.data=data;result.sourceLp=lp;result.options=options;
            for(const auto& c:columns){work.check();result.sourceColumns.push_back(c);}work.check();
        }
    } catch(const Cuts::SeparationStop& e) {result.status=e.status;result.message="RCC snapshot work interrupted";}
      catch(const std::bad_alloc&) {result.status=Cuts::SeparationStatus::ResourceLimit;result.message="RCC snapshot allocation failed";}
      catch(const std::exception& e) {result.status=Cuts::SeparationStatus::Error;result.message=e.what();}
    if(result.status!=Cuts::SeparationStatus::Complete){result.candidates.clear();result.sourceColumns.clear();result.data.reset();}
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
    const auto& old=batch.sourceLp;
    require(old.stageId==lp.stageId && old.modelRevision==lp.modelRevision && old.stamp==lp.stamp && old.context==lp.context &&
        old.ng==lp.ng && old.cuts==lp.cuts && old.lambda==lp.lambda && old.phase==lp.phase,"stale RCC batch LP/domain");
    require(batch.sourceColumns.size()==columns.size(),"stale RCC batch columns");
    for(std::size_t j=0;j<columns.size();++j) {
        work.check();const auto& a=batch.sourceColumns[j];const auto& b=columns[j];
        require(a.id==b.id && a.lpColumn==b.lpColumn && a.cost==b.cost && a.route.startKey==b.route.startKey && a.route.customerSequence==b.route.customerSequence,"different RCC batch columns");
    }
    const auto local=separationInput(*data,lp,columns,work);
    const auto active=lp.cuts?std::count_if(lp.cuts->definitions.begin(),lp.cuts->definitions.end(),[](const auto& c){return c.family==Cuts::CutFamily::Rcc;}):0;
    require(active<=batch.options.maxActiveCuts && batch.candidates.size()<=batch.options.maxNewCuts && batch.candidates.size()<=batch.options.maxActiveCuts-active,"RCC batch quota exceeded");
    std::vector<std::vector<int>> sets;std::set<std::vector<int>> seen;
    if(lp.cuts)for(const auto& c:lp.cuts->definitions)if(c.family==Cuts::CutFamily::Rcc)seen.insert(c.customers);
    for(const auto& candidate:batch.candidates) {
        work.check();require(std::is_sorted(candidate.customers.begin(),candidate.customers.end()) &&
            std::adjacent_find(candidate.customers.begin(),candidate.customers.end())==candidate.customers.end() && seen.insert(candidate.customers).second,"noncanonical/duplicate RCC candidate");
        require(candidate.rhs==rhs(*data,candidate.customers),"candidate RHS changed");
        Cuts::CutDefinition cut{0,Cuts::CutFamily::Rcc,candidate.customers,candidate.rhs};long double lhs=0;
        for(std::size_t j=0;j<local.size();++j){work.check();lhs+=static_cast<long double>(lp.lambda[j])*RCCs::internalCoefficient(cut,local[j]);}
        require(std::isfinite(batch.options.violationTolerance) && batch.options.violationTolerance>0 && lhs-cut.rhs>batch.options.violationTolerance,"candidate no longer violated");
        sets.emplace_back();for(int i:candidate.customers){work.check();sets.back().push_back(data->stage.customers.at(i-1).id);}
    }
    work.check();auto result=appendRccCuts(data,lp.cuts,sets,nextId);work.check();return result;
}
LmSrcCutBatch separateLmSrcCuts(std::shared_ptr<const StageData> data,const RmpLpResult& lp,
    std::span<const RmpColumn> columns,const Cuts::LmSrcSeparationOptions& o,const Cuts::SeparationBudget& budget) {
    LmSrcCutBatch out;Cuts::SeparationWork work{budget};const auto began=std::chrono::steady_clock::now();
    try {
        work.check();require(bool(data),"null lm separation data");const auto local=separationInput(*data,lp,columns,work);
        std::vector<Cuts::CutColumnView> views;for(std::size_t j=0;j<local.size();++j){work.check();views.push_back({local[j],lp.lambda[j]});}
        const auto existing=lp.cuts?std::span<const Cuts::CutDefinition>(lp.cuts->definitions):std::span<const Cuts::CutDefinition>{};
        // Bind owned provenance BEFORE discovery can consume its soft work allowance.
        out.data=data;out.sourceLp=lp;out.options=o;
        for(const auto& c:columns){work.check();out.sourceColumns.push_back(c);}work.check();
        static_cast<Cuts::LmSrcSeparationResult&>(out)=Rank1Cuts::separate(data->n(),views,existing,o,work);
        if(std::chrono::steady_clock::now()>=budget.deadline)throw Cuts::SeparationStop{Cuts::SeparationStatus::TimeLimit};
    }catch(const Cuts::SeparationStop& e){out.status=e.status;out.message="lm snapshot interrupted";}
     catch(const std::bad_alloc&){out.status=Cuts::SeparationStatus::ResourceLimit;out.message="lm snapshot allocation failed";}
     catch(const std::exception& e){out.status=Cuts::SeparationStatus::Error;out.message=e.what();}
    if(!Cuts::usableLmBatch(out.status)){out.candidates.clear();out.sourceColumns.clear();out.data.reset();}
    out.statistics.work=work.used;out.statistics.accepted=out.candidates.size();
    out.statistics.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();return out;
}
std::size_t estimateLmCommitWork(const RmpLpResult& lp,std::span<const RmpColumn> columns,
    std::size_t maxUpdates,std::size_t maxMemory,Cuts::SeparationWork& work) {
    const auto max=std::numeric_limits<std::size_t>::max();
    auto add=[&](std::size_t a,std::size_t b){return b>max-a?max:a+b;};
    auto mul=[&](std::size_t a,std::size_t b){return a && b>max/a?max:a*b;};
    work.check();std::size_t visits=0;
    for(const auto& col:columns){work.check();visits=add(visits,col.route.customerSequence.size());}
    const auto rows=add(lp.cuts?lp.cuts->definitions.size():0,lp.ng?ngBranchRows(lp.context).size():0);
    // commit: initial/final checks, provenance + input, existing rows, then
    // per candidate validation + visits + original-ID conversion (base <= 5).
    auto total=add(3,add(mul(2,columns.size()),visits));
    total=add(total,mul(rows,columns.size()));
    return add(total,mul(maxUpdates,add(6,add(visits,maxMemory))));
}
std::shared_ptr<const CutState> commitLmSrcBatch(const std::shared_ptr<const StageData>& data,const LmSrcCutBatch& batch,
    const RmpLpResult& lp,std::span<const RmpColumn> columns,Cuts::CutId& nextId,const Cuts::SeparationBudget& budget,std::size_t* workUsed) {
    Cuts::SeparationWork work{budget};CommitWorkReport report{work,workUsed};work.check();
    require(data && batch.data==data && Cuts::usableLmBatch(batch.status),"unusable lm batch");
    require(batch.status!=Cuts::SeparationStatus::Partial || !batch.candidates.empty(),"empty Partial lm batch");
    const auto& old=batch.sourceLp;
    require(old.stageId==lp.stageId && old.modelRevision==lp.modelRevision && old.stamp==lp.stamp && old.context==lp.context &&
        old.ng==lp.ng && old.cuts==lp.cuts && old.lambda==lp.lambda && old.phase==lp.phase,"stale lm batch LP/domain");
    require(batch.sourceColumns.size()==columns.size(),"stale lm batch columns");
    for(std::size_t j=0;j<columns.size();++j){work.check();const auto& a=batch.sourceColumns[j];const auto& b=columns[j];
        require(a.id==b.id && a.lpColumn==b.lpColumn && a.cost==b.cost && a.route.startKey==b.route.startKey && a.route.customerSequence==b.route.customerSequence,"different lm batch columns");}
    const auto local=separationInput(*data,lp,columns,work);
    require(batch.candidates.size()<=batch.options.maxUpdates && std::isfinite(batch.options.violationTolerance) && batch.options.violationTolerance>0,"invalid lm batch options");
    std::map<std::vector<int>,const Cuts::CutDefinition*> previous;
    if(lp.cuts)for(const auto& c:lp.cuts->definitions)if(c.family==Cuts::CutFamily::LmSrc)previous[Rank1Cuts::key(c)]=&c;
    std::size_t active=previous.size();std::set<std::vector<int>> seen;std::vector<Cuts::LmSrcSpec> specs;
    for(const auto& candidate:batch.candidates) {
        work.check();const auto& c=candidate.definition;Rank1Cuts::validate(c,data->n());
        const auto identity=Rank1Cuts::key(c);
        require(seen.insert(identity).second && c.memory.size()<=batch.options.maxMemory,"duplicate lm candidate/memory quota");
        auto found=previous.find(identity);
        if(found!=previous.end()) {const auto& oldCut=*found->second;
            require(c.id==oldCut.id && c.memory!=oldCut.memory && std::includes(c.memory.begin(),c.memory.end(),oldCut.memory.begin(),oldCut.memory.end()),"lm update shrinks memory or changes ID");
        } else {require(c.id==0,"new lm candidate already has ID");++active;}
        long double lhs=0;for(std::size_t j=0;j<local.size();++j){unsigned char residue=0;int count=0;
            for(int i:local[j]){work.check();count+=Rank1Cuts::advance(c,residue,i);}lhs+=static_cast<long double>(lp.lambda[j])*count;}
        require(lhs-c.rhs>batch.options.violationTolerance,"lm candidate no longer violated");
        specs.emplace_back();for(int i:c.customers){work.check();specs.back().customers.push_back(data->stage.customers.at(i-1).id);}
        specs.back().multipliers=c.multipliers;specs.back().denominator=c.denominator;
        for(int i:c.memory){work.check();specs.back().memory.push_back(data->stage.customers.at(i-1).id);}
    }
    require(active<=batch.options.maxActiveCuts,"lm active quota exceeded");
    work.check();auto out=appendLmSrcCuts(data,lp.cuts,specs,nextId);work.check();return out;
}
}
