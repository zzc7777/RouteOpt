// Fixed-input contracts/benchmark for the existing pricing kernel (not a feasibility oracle).
#include "pricing_internal.hpp"
#include "cut_controller.hpp"
#include <iostream>
#include <iomanip>
#include <cmath>
using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::PricingDetail;
namespace {
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
StageProblem sample() {
    StageProblem s;s.stageId=71;s.instanceName="kernel-fixed";
    s.originStart={0,StartKind::Origin,0,{0,0},0,12};s.returnDepot={{0,0},100};
    for(int i=0;i<8;++i)s.customers.push_back({3+i*7,{double(i%4+1),double(i/4+1)},1,0,80,1});
    s.externalStarts={{3,StartKind::External,1,{1,1},5,3},{42,StartKind::External,2,{1,1},20,6}};
    return s;
}
RmpDuals duals(const StageProblem& s) {
    RmpDuals d;d.stageId=s.stageId;d.phase=RmpPhase::Cost;
    for(const auto& c:s.customers)d.customers[c.id]=7.25+double(c.id%5);
    for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=double(k.startKey%7)-3.;
    return d;
}
void fixed() {
    auto s=sample();auto d=duals(s);DVRP_PricingController p(s);
    for(auto phase:{RmpPhase::Cost,RmpPhase::Feasibility})for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph}) {
        d.phase=phase;PricingOptions o;o.backend=backend;o.maxNegativeRoutesPerStart=16;
        const auto a=p.price(d,o),b=p.price(d,o);
        check(a.status==PricingStatus::Complete && b.status==a.status,"fixed pricing incomplete");
        check(a.starts.size()==3 && a.candidates.size()==b.candidates.size(),"fixed output changed");
        for(std::size_t i=0;i<a.starts.size();++i) {
            check(a.starts[i].minimumReducedCost==b.starts[i].minimumReducedCost,"workspace reuse changed min rc");
            std::cout<<"MIN "<<int(phase)<<' '<<int(backend)<<' '<<a.starts[i].startKey<<' '<<*a.starts[i].minimumReducedCost<<'\n';
        }
        for(const auto& c:a.candidates){std::cout<<"ROUTE "<<c.route.startKey<<' '<<c.reducedCost;for(int id:c.route.customerSequence)std::cout<<' '<<id;std::cout<<'\n';}
    }
}
void polling() {
    auto s=sample();PreparedStage p(s);auto d=duals(s);PricingOptions o;
    Budget budget{Clock::now(),o};PricingStatistics stats;Work w(p,s.originStart,d,budget,stats);
    Label a,b;a.time=b.time=1;a.load=b.load=1;a.vertex=b.vertex=1;
    for(int i=0;i<7;++i)w.dominates(a,b);
    o.timeLimitSeconds=0;bool stopped=false;
    for(int i=0;i<64 && !stopped;++i)try{w.dominates(a,b);}catch(const Interrupted& e){check(e.status==PricingStatus::TimeLimit,"wrong interruption");stopped=true;}
    check(stopped,"dominance failed to poll within 64 comparisons");
    o.timeLimitSeconds=60;o.level=PricingLevel::Light;o.heuristicTimeLimitSeconds=0;stopped=false;
    for(int i=0;i<64 && !stopped;++i)try{w.dominates(a,b);}catch(const HeuristicQuotaReached&){stopped=true;}
    check(stopped,"soft quota failed to poll within 64 comparisons");
}
void benchmark() {
    auto s=sample();PreparedStage p(s);auto d=duals(s);PricingOptions o;o.timeLimitSeconds=60;
    Budget budget{Clock::now(),o};PricingStatistics stats;Work w(p,s.originStart,d,budget,stats);
    Label a,b;a.vertex=b.vertex=1;a.time=b.time=1;a.load=b.load=1;
    a.visited.set(1);b.visited.set(1);b.visited.set(2);
    std::size_t yes=0;const auto began=Clock::now();
    for(std::size_t i=0;i<30000000;++i){a.rc=double(i%3);b.rc=1;yes+=w.dominates(a,b);}
    check(yes==20000000 && stats.dominanceChecks==30000000,"benchmark changed dominance");
    std::cout<<"DOM seconds="<<std::chrono::duration<double>(Clock::now()-began).count()<<" comparisons="<<stats.dominanceChecks<<" true="<<yes<<'\n';
}
}
int main(int argc,char** argv) {
    try {std::cout<<std::setprecision(17);const std::string mode=argc>1?argv[1]:"fixed";
        if(mode=="fixed")fixed();else if(mode=="polling")polling();else if(mode=="benchmark")benchmark();else throw std::invalid_argument("unknown mode");
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
