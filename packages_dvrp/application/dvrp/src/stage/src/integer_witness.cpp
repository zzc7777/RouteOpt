/* RouteOpt DVRP, GPL-3.0. Extracted from branch_and_price/integer_recovery.cpp.
 * Independent coverage/resource verification; no solver, pricing search or dynamic mutation. */
#include "integer_witness.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
namespace {
void require(bool ok,const char* msg) { if (!ok) throw std::invalid_argument(std::string("BP verification: ")+msg); }
double finite(double x) { require(std::isfinite(x),"nonfinite arithmetic"); return x; }
void loc(Location p) { finite(p.x); finite(p.y); }
}
namespace IntegerWitnessDetail {
double routeCost(const StageProblem& s,const BranchContext& ctx,const StageRoute& r,bool ngWalk,bool relaxCapacity) {
    const StartSpec* start=&s.originStart;
    if (r.startKey) {
        auto it=std::find_if(s.externalStarts.begin(),s.externalStarts.end(),[&](const auto& k){return k.startKey==r.startKey;});
        require(it!=s.externalStarts.end(),"unknown start"); start=&*it;
    }
    require(r.startKey!=0 || !r.customerSequence.empty(),"empty origin route");
    std::set<int> seen; double time=start->startTime,load=0,cost=0; auto previous=start->location;
    for (int id:r.customerSequence) {
        auto it=std::find_if(s.customers.begin(),s.customers.end(),[&](const auto& c){return c.id==id;});
        require(it!=s.customers.end()&&(ngWalk||seen.insert(id).second),"unknown/repeated customer");
        double d=routeOptDistance(previous,it->location);
        cost=finite(cost+d); load=finite(load+it->demand); time=std::max(finite(time+d),it->readyTime);
        require((relaxCapacity || load<=start->remainingCapacity+TOLERANCE) && time<=it->dueDate+TOLERANCE,"capacity/time window violation");
        time=finite(time+it->serviceTime); previous=it->location;
    }
    double d=routeOptDistance(previous,s.returnDepot.location); cost=finite(cost+d);
    require(finite(time+d)<=s.returnDepot.deadline+TOLERANCE,"late return");
    if(ngWalk) {
        require(r.customerSequence.size()<=s.customers.size(),"ng visit cap exceeded");
        auto zero=ctx;zero.decisions.erase(std::remove_if(zero.decisions.begin(),zero.decisions.end(),[](const auto& d){return std::get<ArcDecision>(d).use;}),zero.decisions.end());
        require(routeAllowed(r,zero),"ng walk violates zero branch");
    } else require(routeAllowed(r,ctx),"route violates node restrictions");
    return cost;
}
}
namespace BpDetail {
void validateStage(const StageProblem& s) {
    require(s.customers.size()+s.externalStarts.size()<=std::size_t(std::numeric_limits<int>::max()),"row capacity exceeded");
    require(finite(s.currentTime)>=0 && finite(s.fixedCostAfterTau)>=0 && finite(s.returnDepot.deadline)>=0,"negative stage value");
    loc(s.returnDepot.location); const auto& o=s.originStart; loc(o.location);
    require(o.kind==StartKind::Origin&&o.startKey==0&&o.locationCustomerId==0,"invalid origin identity");
    require(finite(o.startTime)==s.currentTime&&finite(o.remainingCapacity)>0&&std::floor(o.remainingCapacity)==o.remainingCapacity,"invalid origin resources");
    require(o.location.x==s.returnDepot.location.x&&o.location.y==s.returnDepot.location.y,"origin/return positions differ");
    std::set<int> customers,starts;
    for(const auto& c:s.customers) {
        require(c.id>0&&customers.insert(c.id).second,"invalid customer ID"); loc(c.location);
        require(finite(c.demand)>=0&&c.demand<=o.remainingCapacity&&std::floor(c.demand)==c.demand,"invalid demand");
        require(finite(c.readyTime)<=finite(c.dueDate)&&finite(c.serviceTime)>=0,"invalid time resources");
    }
    for(const auto& k:s.externalStarts) {
        require(k.kind==StartKind::External&&k.startKey>0&&starts.insert(k.startKey).second,"invalid external identity"); loc(k.location);
        require(k.locationCustomerId>0&&!customers.contains(k.locationCustomerId),"invalid external anchor");
        require(finite(k.startTime)>=s.currentTime&&finite(k.remainingCapacity)>=0&&k.remainingCapacity<=o.remainingCapacity
                &&std::floor(k.remainingCapacity)==k.remainingCapacity,"invalid external resources");
    }
}
}
using IntegerWitnessDetail::routeCost;
IntegerWitness validateIntegerRoutes(const StageProblem& s,const BranchContext& context,const std::vector<StageRoute>& routes) {
    BpDetail::validateStage(s); const auto ctx=normalizeBranches(s,context);
    IntegerWitness w{s.stageId,ctx,routes,0,0}; std::map<int,int> customers,starts;
    for(const auto& c:s.customers)customers[c.id]=0;
    for(const auto& k:s.externalStarts)starts[k.startKey]=0;
    for(const auto& r:routes) {
        w.routeCost=finite(w.routeCost+routeCost(s,ctx,r));
        for(int id:r.customerSequence)require(++customers.at(id)==1,"duplicate customer coverage");
        if(r.startKey)require(++starts.at(r.startKey)==1,"duplicate external coverage");
    }
    for(const auto& [id,n]:customers)require(n==1,"missing customer");
    for(const auto& [id,n]:starts)require(n==1,"missing external continuation");
    w.totalPlannedCost=finite(w.routeCost+s.fixedCostAfterTau); return w;
}

std::optional<IntegerWitness> captureLpIntegerWitness(const StageProblem& s,const BranchContext& context,
    const RmpLpResult& lp,const std::vector<RmpColumn>& columns,bool allowUnusedSoftBox) {
    if(lp.status!=RmpLpStatus::OptimalRmp || lp.phase!=RmpPhase::Cost)return {};
    // Perturbation columns never represent vehicles. Only try the actual
    // route set if every perturbation is unused; reprice it independently.
    if(lp.softBoxActive && (!allowUnusedSoftBox || !(lp.maxSoftBoxValue<TOLERANCE)))return {};
    require(lp.stageId==s.stageId && lp.context==context,"integer LP identity mismatch");
    require(lp.lambda.size()==columns.size(),"integer LP/column count mismatch");
    require(lp.artificialSum && std::isfinite(*lp.artificialSum),"missing/nonfinite artificial mass");
    if(std::abs(*lp.artificialSum)>TOLERANCE)return {};
    for(double value:lp.artificial) {
        require(std::isfinite(value),"nonfinite artificial variable");
        if(std::abs(value)>TOLERANCE)return {};
    }
    bool integral=true;
    for(std::size_t j=0;j<columns.size();++j) {
        require(columns[j].id==j,"integer LP/column identity mismatch");
        const double value=lp.lambda[j];
        require(std::isfinite(value),"nonfinite route weight");
        if(std::abs(value)>TOLERANCE && std::abs(value-1)>TOLERANCE)integral=false;
    }
    if(!integral)return {};
    std::vector<StageRoute> routes;
    for(std::size_t j=0;j<columns.size();++j)
        if(lp.lambda[j]>=1-TOLERANCE)routes.push_back(columns[j].route);
    // Near-integer weights are ONLY a proposal: exact coverage, elementary visits,
    // resources and node restrictions decide. Do not trust cached costs or LP objective.
    try { return validateIntegerRoutes(s,context,routes); }
    catch(const std::invalid_argument&) { return {}; }
}
}
