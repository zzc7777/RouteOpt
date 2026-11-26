// Independent small route universe. Never calls production feasibility/branch filters.
#include "pricing_internal.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
namespace {
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
double dist(Location a,Location b){float q=float((a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y));return std::floor((double(std::sqrt(q))+1e-6)*10)/10;}
bool allowed(const StageRoute& r,const BranchContext& context){
    auto member=[&](RfElement e){return e.kind==RfElementKind::ExternalStart?r.startKey==e.key:std::find(r.customerSequence.begin(),r.customerSequence.end(),e.key)!=r.customerSequence.end();};
    for(const auto& d:context.decisions){
        if(const auto* f=std::get_if<RfDecision>(&d)){bool a=member(f->first),b=member(f->second);if(f->together?a!=b:a&&b)return false;}
        else {const auto& e=std::get<ArcDecision>(d);const auto& seq=r.customerSequence;bool has=false,incident=false;
            for(std::size_t j=0;j<=seq.size();++j){ArcEndpoint a=j?ArcEndpoint{ArcEndpointKind::Customer,seq[j-1]}:ArcEndpoint{ArcEndpointKind::Source,0};
                ArcEndpoint b=j<seq.size()?ArcEndpoint{ArcEndpointKind::Customer,seq[j]}:ArcEndpoint{ArcEndpointKind::Return,0};
                if(a==e.arc.from&&b==e.arc.to)has=true;}
            for(int id:seq)if((e.arc.from.kind==ArcEndpointKind::Customer&&id==e.arc.from.customerId)||(e.arc.to.kind==ArcEndpointKind::Customer&&id==e.arc.to.customerId))incident=true;
            if(!e.use){if(r.startKey==e.arc.startKey&&has)return false;}
            else if(incident && (r.startKey!=e.arc.startKey||!has))return false;
            else if(e.arc.from.kind==ArcEndpointKind::Source&&e.arc.to.kind==ArcEndpointKind::Return&&r.startKey==e.arc.startKey&&!seq.empty())return false;
        }
    }return true;
}
struct OracleRoute{StageRoute route;double cost;};
std::vector<OracleRoute> universe(const StageProblem& s,const BranchContext& context){
    std::vector<OracleRoute> all;std::vector<StartSpec> starts{s.originStart};starts.insert(starts.end(),s.externalStarts.begin(),s.externalStarts.end());
    for(const auto& k:starts)for(unsigned mask=0;mask<(1u<<s.customers.size());++mask){
        std::vector<int> ids;for(unsigned i=0;i<s.customers.size();++i)if(mask&(1u<<i))ids.push_back(s.customers[i].id);std::sort(ids.begin(),ids.end());
        do{if(ids.empty()&&k.kind==StartKind::Origin)continue;StageRoute r{k.startKey,ids};if(!allowed(r,context))continue;
            double time=k.startTime,load=0,cost=0;Location p=k.location;bool good=true;
            for(int id:ids){const auto& c=*std::find_if(s.customers.begin(),s.customers.end(),[&](const auto& x){return x.id==id;});double a=dist(p,c.location);cost+=a;time=std::max(time+a,c.readyTime);load+=c.demand;
                if(time>c.dueDate+1e-6||load>k.remainingCapacity+1e-6)good=false;time+=c.serviceTime;p=c.location;}
            double a=dist(p,s.returnDepot.location);if(good&&time+a<=s.returnDepot.deadline+1e-6)all.push_back({r,cost+a});
        }while(std::next_permutation(ids.begin(),ids.end()));
    }return all;
}
double reduced(const OracleRoute& r,const RmpDuals& d){double rc=d.phase==RmpPhase::Cost?r.cost:0;for(int id:r.route.customerSequence)rc-=d.customers.at(id);if(r.route.startKey)rc-=d.externalStarts.at(r.route.startKey);return rc;}
StageProblem sample(){StageProblem s;s.stageId=11;s.originStart={0,StartKind::Origin,0,{0,0},0,3};s.returnDepot={{0,0},60};s.customers={{3,{2,0},1,0,40,1},{9,{3,0},1,0,40,1},{17,{4,0},1,0,40,1}};s.externalStarts={{3,StartKind::External,99,{1,0},5,2},{8,StartKind::External,88,{5,0},10,0}};return s;}
RmpDuals duals(const StageProblem& s,const BranchContext& c,RmpPhase phase){RmpDuals d;d.stageId=s.stageId;d.modelRevision=3;d.context=c;d.phase=phase;for(const auto& x:s.customers)d.customers[x.id]=phase==RmpPhase::Cost?10:1;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=phase==RmpPhase::Cost?12:1;return d;}
void audit(const PricingResult& p,const std::vector<OracleRoute>& all,const RmpDuals& d){
    if(p.status!=PricingStatus::HeuristicFinished&&p.status!=PricingStatus::HeuristicLimit)throw std::runtime_error("not heuristic status: "+p.message);check(p.starts.empty(),"heuristic published exact minima");
    std::set<std::pair<int,std::vector<int>>> seen;
    for(const auto& r:p.candidates){check(seen.emplace(r.route.startKey,r.route.customerSequence).second,"duplicate candidate");
        auto it=std::find_if(all.begin(),all.end(),[&](const auto& x){return x.route.startKey==r.route.startKey&&x.route.customerSequence==r.route.customerSequence;});
        check(it!=all.end(),"candidate absent from independent universe");check(std::abs(it->cost-r.cost)<1e-8&&std::abs(reduced(*it,d)-r.reducedCost)<1e-8&&r.reducedCost<-1e-5,"incorrect cost/rc");}
}
void run(const std::string& name){
    auto s=sample();
    if(name=="random"){
        std::mt19937 rng(20261111);std::size_t candidates=0;
        for(int t=0;t<200;++t){s=sample();s.originStart.remainingCapacity=1+rng()%4;
            for(auto& c:s.customers){c.location={double(rng()%12),double(rng()%9)};c.demand=rng()%2;c.readyTime=rng()%5;c.dueDate=10+rng()%40;}
            for(auto& k:s.externalStarts){k.startTime=rng()%12;k.remainingCapacity=rng()%(unsigned(s.originStart.remainingCapacity)+1);}
            BranchContext ctx;ctx.nodeId=t%3;ctx.strategy=t%2?BranchStrategy::RyanFoster:BranchStrategy::StartDirectedArc;
            if(t%3==0)ctx.decisions.push_back(RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,9},t%2==0}),ctx.strategy=BranchStrategy::RyanFoster;
            else if(t%3==1)ctx.decisions.push_back(RfDecision{{RfElementKind::ExternalStart,3},{RfElementKind::Customer,17},t%2==0}),ctx.strategy=BranchStrategy::RyanFoster;
            else ctx.decisions.push_back(ArcDecision{{t%2?3:0,{ArcEndpointKind::Customer,3},{ArcEndpointKind::Customer,9}},t%2==0}),ctx.strategy=BranchStrategy::StartDirectedArc;
            auto all=universe(s,ctx);DVRP_PricingController controller(s,ctx);
            for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}){auto d=duals(s,normalizeBranches(s,ctx),phase);for(auto& [id,v]:d.customers)v=double(int(rng()%31)-10);
                for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(auto level:{PricingLevel::Light,PricingLevel::Heavy}){
                    PricingOptions o;o.backend=backend;o.level=level;o.maxNegativeRoutesPerStart=16;o.heuristicTimeLimitSeconds=5;
                    auto p=controller.price(d,o);audit(p,all,d);candidates+=p.candidates.size();
                    o.level=PricingLevel::Exact;auto exact=controller.price(d,o);check(exact.status==PricingStatus::Complete,"exact after heuristic failed");
                    for(const auto& k:exact.starts){double best=1e100;for(const auto& r:all)if(r.route.startKey==k.startKey)best=std::min(best,reduced(r,d));
                        check(k.hasFeasibleRoute==(best<1e99),"exact route existence polluted");if(k.hasFeasibleRoute)check(std::abs(*k.minimumReducedCost-best)<1e-8,"exact minimum polluted");}
                }}
        }check(candidates>0,"no candidate coverage");std::cout<<"200 stages, 1600 heuristic + 1600 exact calls, candidates="<<candidates<<'\n';return;
    }
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}){
        DVRP_PricingController controller(s);auto d=duals(s,{},RmpPhase::Cost);PricingOptions o;o.backend=backend;o.level=PricingLevel::Light;o.maxNegativeRoutesPerStart=16;
        if(name=="quotas"){
            o.heuristicMaxLabels=2;auto p=controller.price(d,o);check(p.status==PricingStatus::HeuristicLimit,"label quota not distinguished");check(!p.candidates.empty(),"soft quota discarded complete external witnesses");audit(p,universe(s,{}),d);
            o.heuristicTimeLimitSeconds=0;p=controller.price(d,o);check(p.status==PricingStatus::HeuristicLimit&&p.candidates.empty()&&p.starts.empty(),"zero soft budget certificate");
            o.level=PricingLevel::Exact;p=controller.price(d,o);check(p.status==PricingStatus::Complete&&!p.candidates.empty(),"empty heuristic suppressed true negatives");
            o.level=PricingLevel::Heavy;o.timeLimitSeconds=0;p=controller.price(d,o);check(p.status==PricingStatus::TimeLimit&&p.candidates.empty(),"hard time ignored");
            o.timeLimitSeconds=60;o.heuristicTimeLimitSeconds=10;o.maxLabels=1;p=controller.price(d,o);check(p.status==PricingStatus::ResourceLimit&&p.candidates.empty(),"hard resource ignored");
            o.maxLabels=200000;o.heuristicMaxLabels=5000;
            if(backend==PricingBackend::BucketGraph){o.maxGraphNodes=1;p=controller.price(d,o);check(p.status==PricingStatus::ResourceLimit&&p.candidates.empty(),"cached graph budget ignored");o.maxGraphNodes=100000;}
            o.level=PricingLevel::Exact;check(controller.price(d,o).status==PricingStatus::Complete,"failure polluted next call");
        }else if(name=="dominance"){
            using namespace PricingDetail;PreparedStage p(s);PricingStatistics stats;Budget b{Clock::now(),o};Work w(p,s.originStart,d,b,stats);
            Label a,c;a.vertex=c.vertex=1;a.rc=-5;c.rc=-3;a.time=20;c.time=10;a.load=2;c.load=1;a.visited.set(1);a.visited.set(2);c.visited.set(1);c.visited.set(3);
            check(w.dominates(a,c),"LIGHT did not relax resource/memory comparison");o.level=PricingLevel::Heavy;check(!w.dominates(a,c),"HEAVY ignored resources");a.time=5;a.load=0;check(w.dominates(a,c),"HEAVY did not relax visited inclusion");
            o.level=PricingLevel::Exact;check(!w.dominates(a,c),"EXACT relaxed memory");o.level=PricingLevel::Light;
            // Compile RF through the real context, rather than mutate one internal
            // mask after construction (other compiled fields must stay consistent).
            BranchContext rf{0,BranchStrategy::RyanFoster,{RfDecision{
                {RfElementKind::Customer,s.customers[1].id},{RfElementKind::Customer,s.customers[2].id},true}}};
            PreparedStage rp(s,rf);auto rd=d;rd.context=rp.context;
            Work rw(rp,s.originStart,rd,b,stats);check(!rw.dominates(a,c),"LIGHT discarded RF state");
        }else if(name=="isolation"){
            auto all=universe(s,{});for(int i=0;i<12;++i){o.level=i%2?PricingLevel::Light:PricingLevel::Heavy;d.phase=i%3?RmpPhase::Cost:RmpPhase::Feasibility;++d.modelRevision;o.bucketCount=i%2?4:25;audit(controller.price(d,o),all,d);}
            o.level=PricingLevel::Exact;check(controller.price(d,o).status==PricingStatus::Complete,"reset failed");
        }else throw std::runtime_error("unknown case");
    }
    if(name=="dominance") {
        // LIGHT at B/C keeps the cheaper prefix through A, although it exhausts Q.
        // Thus A-B/A-C cost 3/2 in rc, while the omitted B-C route has rc=-5.
        StageProblem t;t.stageId=11;t.originStart={0,StartKind::Origin,0,{0,0},0,2};t.returnDepot={{0,0},100};
        t.customers={{1,{10,0},1,0,90,0},{2,{10,0},1,0,90,0},{3,{10,0},1,0,90,0}};
        auto d=duals(t,{},RmpPhase::Cost);d.customers={{1,5},{2,12},{3,13}};
        DVRP_PricingController controller(t);PricingOptions o;o.level=PricingLevel::Light;o.heuristicTimeLimitSeconds=10;
        auto h=controller.price(d,o);check(h.status==PricingStatus::HeuristicFinished&&h.candidates.empty()&&h.starts.empty(),"LIGHT missed-column counterexample changed");
        o.level=PricingLevel::Exact;auto e=controller.price(d,o);check(e.status==PricingStatus::Complete&&e.starts.size()==1&&!e.candidates.empty(),"EXACT failed after empty LIGHT");
        check(std::abs(*e.starts[0].minimumReducedCost+5)<1e-8,"counterexample exact rc");
        const auto all=universe(t,{});double best=1e100;for(const auto& r:all)best=std::min(best,reduced(r,d));check(std::abs(best+5)<1e-8,"counterexample oracle");
    }
}
}
int main(int argc,char** argv){try{check(argc==2,"case required");run(argv[1]);std::cout<<"layered pricing passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
