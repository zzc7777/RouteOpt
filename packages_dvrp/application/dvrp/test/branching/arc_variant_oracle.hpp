// Independent test coefficients: never call production route projection/filtering.
#pragma once
#include "branching.hpp"
#include "stage_reference.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <random>
#include <fstream>
#include <iomanip>
#include <stdexcept>
namespace ArcOracle {
using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::Testing;
inline constexpr BranchStrategy strategies[]{BranchStrategy::StartDirectedArc,BranchStrategy::StartUndirectedEdge,
    BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge};
inline bool aggregate(BranchStrategy s){return s==BranchStrategy::AggregatedDirectedArc||s==BranchStrategy::AggregatedUndirectedEdge;}
inline bool undirected(BranchStrategy s){return s==BranchStrategy::StartUndirectedEdge||s==BranchStrategy::AggregatedUndirectedEdge;}
inline void check(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
inline void close(double a,double b,const char* why="objective mismatch"){check(std::isfinite(a)&&std::isfinite(b)&&std::abs(a-b)<1e-6,why);}
inline ArcEndpoint C(int id){return {ArcEndpointKind::Customer,id};}
inline const ArcEndpoint S{ArcEndpointKind::Source,0},D{ArcEndpointKind::Return,0};
inline StageProblem sample(){StageProblem s;s.stageId=73;s.originStart={0,StartKind::Origin,0,{0,0},0,3};s.returnDepot={{0,0},100};
    s.customers={{3,{3,0},1,0,90,0},{5,{5,0},1,0,90,0},{8,{1,0},1,0,90,0}};
    s.externalStarts={{3,StartKind::External,99,{2,0},1,3},{42,StartKind::External,98,{4,0},2,2}};return s;}
inline StageProblem randomStage(std::mt19937& rng,int trial){auto s=sample();s.customers.clear();s.externalStarts.clear();
    s.originStart.remainingCapacity=1+rng()%4;s.fixedCostAfterTau=(trial%9)*.17;
    for(unsigned j=0,n=rng()%6;j<n;++j)s.customers.push_back({int(3+7*j),{double(rng()%10),double(rng()%8)},double(rng()%2),double(rng()%5),double(8+rng()%60),double(rng()%3)});
    for(unsigned j=0,n=rng()%4;j<n;++j)s.externalStarts.push_back({int(3+19*j),StartKind::External,int(70+j),{double(rng()%8),double(rng()%8)},double(rng()%7),double(rng()%(unsigned(s.originStart.remainingCapacity)+1))});return s;}
inline int covers(const StageRoute& r,int id){return int(std::count(r.customerSequence.begin(),r.customerSequence.end(),id));}
inline int coefficient(const StageRoute& r,const ArcDecision& rule,BranchStrategy strategy){
    const auto& a=rule.arc;const auto& seq=r.customerSequence;
    if((!aggregate(strategy)||a.from.kind==ArcEndpointKind::Source)&&a.startKey!=r.startKey)return 0;
    if(a.from.kind==ArcEndpointKind::Source)return a.to.kind==ArcEndpointKind::Return?seq.empty():!seq.empty()&&seq.front()==a.to.customerId;
    if(a.to.kind==ArcEndpointKind::Return)return !seq.empty()&&seq.back()==a.from.customerId;
    int count=0;for(std::size_t j=1;j<seq.size();++j){
        count+=seq[j-1]==a.from.customerId&&seq[j]==a.to.customerId;
        if(undirected(strategy))count+=seq[j-1]==a.to.customerId&&seq[j]==a.from.customerId;
    }return count;
}
inline bool allowed(const StageRoute& r,const BranchContext& c){for(const auto& d:c.decisions){const auto& a=std::get<ArcDecision>(d);const int b=coefficient(r,a,c.strategy);
    if(!a.use){if(b)return false;continue;}
    if(a.arc.from.kind==ArcEndpointKind::Customer&&covers(r,a.arc.from.customerId)!=b)return false;
    if(a.arc.to.kind==ArcEndpointKind::Customer&&covers(r,a.arc.to.customerId)!=b)return false;
    if(a.arc.from.kind==ArcEndpointKind::Source&&a.arc.to.kind==ArcEndpointKind::Return&&int(r.startKey==a.arc.startKey)!=b)return false;
}return true;}
inline std::vector<ArcDecision> candidates(const EnumeratedStage& all,BranchStrategy strategy){std::set<ArcDecision> out;
    for(const auto& entry:all.routes()){const auto& r=entry.route;std::vector<ArcEndpoint> walk{S};for(int id:r.customerSequence)walk.push_back(C(id));walk.push_back(D);
        for(std::size_t j=1;j<walk.size();++j){auto a=walk[j-1],b=walk[j];if(undirected(strategy)&&b<a)std::swap(a,b);
            const int key=aggregate(strategy)&&a.kind!=ArcEndpointKind::Source?-1:r.startKey;out.insert({{key,a,b},false});}}
    return {out.begin(),out.end()};}
inline void auditRoutes(const EnumeratedStage& all,const std::vector<StageRoute>& routes,double expected,const BranchContext& context={}){
    std::map<int,int> clients,starts;for(const auto& c:all.problem().customers)clients[c.id]=0;for(const auto& k:all.problem().externalStarts)starts[k.startKey]=0;
    double cost=0;for(const auto& r:routes){auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& x){return x.route.startKey==r.startKey&&x.route.customerSequence==r.customerSequence;});
        check(it!=all.routes().end(),"witness outside independent universe");check(allowed(r,context),"witness violates independent branch check");cost+=it->cost;
        for(int id:r.customerSequence)++clients.at(id);if(r.startKey)++starts.at(r.startKey);}
    for(auto [id,n]:clients)check(n==1,"customer coverage");for(auto [id,n]:starts)check(n==1,"external coverage");close(cost,expected);
}
inline void saveFailure(const StageProblem& s,int trial){std::ofstream f("arc-variant-failure-20261111-"+std::to_string(trial)+".txt");
    f<<std::setprecision(17)<<"seed 20261111 trial "<<trial<<"\nstage "<<s.stageId<<' '<<s.currentTime<<' '<<s.fixedCostAfterTau<<'\n';
    auto start=[&](const StartSpec& k){f<<"start "<<k.startKey<<' '<<int(k.kind)<<' '<<k.locationCustomerId<<' '<<k.location.x<<' '<<k.location.y<<' '<<k.startTime<<' '<<k.remainingCapacity<<'\n';};
    start(s.originStart);for(const auto& k:s.externalStarts)start(k);for(const auto& c:s.customers)f<<"customer "<<c.id<<' '<<c.location.x<<' '<<c.location.y<<' '<<c.demand<<' '<<c.readyTime<<' '<<c.dueDate<<' '<<c.serviceTime<<'\n';
    f<<"return "<<s.returnDepot.location.x<<' '<<s.returnDepot.location.y<<' '<<s.returnDepot.deadline<<'\n';}
}
