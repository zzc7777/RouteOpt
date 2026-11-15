#include "pricing_internal.hpp"
#include "ng_oracle.hpp"
#include <iostream>
using namespace NgOracle;
using namespace RouteOpt::Application::DVRP::PricingDetail;
namespace {
constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
void compare(StageProblem s,BranchContext c,std::size_t size,std::mt19937& rng) {
    c=normalizeBranches(s,c);auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,size);
    const auto all=walks(*ng,c);DVRP_PricingController p(data,c);p.bindNg(ng);
    for(auto phase:{RmpPhase::Cost,RmpPhase::Feasibility}) {
        RmpDuals d;d.stageId=s.stageId;d.context=c;d.phase=phase;d.ng=ng;d.stamp={71,ng->revision};
        for(const auto& x:s.customers)d.customers[x.id]=double(int(rng()%61)-15)/3;
        for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=double(int(rng()%29)-10)/3;
        for(const auto& a:ngBranchRows(c))d.branches[a]=double(int(rng()%41)-20)/3;
        for(auto backend:backends) {
            PricingOptions o;o.backend=backend;o.bucketCount=7;o.maxNegativeRoutesPerStart=16;
            for(auto level:{PricingLevel::Exact,PricingLevel::Light,PricingLevel::Heavy}) {
                o.level=level;auto result=p.price(d,o);check(result.status==PricingStatus::Complete || result.status==PricingStatus::HeuristicFinished || result.status==PricingStatus::HeuristicLimit,result.message);
                if(level==PricingLevel::Exact)for(const auto& k:result.starts) {
                    double expected=std::numeric_limits<double>::infinity();
                    for(const auto& r:all)if(r.route.startKey==k.startKey)expected=std::min(expected,rc(r,d));
                    check(k.hasFeasibleRoute==std::isfinite(expected),"ng feasibility differs");
                    if(k.minimumReducedCost)close(*k.minimumReducedCost,expected,"ng minimum differs from exhaustive walks");
                } else check(result.starts.empty(),"heuristic proof leaked");
                for(const auto& r:result.candidates) {
                    auto it=std::find_if(all.begin(),all.end(),[&](const auto& q){return q.route.startKey==r.route.startKey&&q.route.customerSequence==r.route.customerSequence;});
                    check(it!=all.end(),"candidate outside independent ng universe");close(r.cost,it->cost);close(r.reducedCost,rc(*it,d));
                }
            }
        }
    }
}
void memory() {
    auto s=sample();s.customers.push_back({17,{8,0},0,0,90,0});
    auto d=std::make_shared<const StageData>(s);auto ng=makeNgState(d,1);StageRoute loop{0,{3,5,8,3}};
    check(ngRouteAllowed(loop,*ng,{}),"test did not permit cycle");
    auto strengthened=strengthenNg(*ng,loop,2);check(bool(strengthened),"cycle not augmented");
    check(!ngRouteAllowed(loop,*strengthened,{}) && ngRouteAllowed(loop,*ng,{}),"mutation/ineffective augmentation");
    check(strengthened->neighborhoods[2].test(1)&&strengthened->neighborhoods[3].test(1),"partial cycle edit");
    check(!strengthenNg(*ng,loop,1),"soft cap ignored");
    auto full=fullNgState(*ng);for(const auto& r:walks(*full,{}))check(!hasRepeatedCustomers(r.route),"full memory permits repeat");
    auto other=std::make_shared<const StageData>(s);bool rejected=false;try{validateNgState(*ng,*other);}catch(...){rejected=true;}check(rejected,"same stageId reused across sessions");
}
void random() {
    std::mt19937 rng(20261114);
    for(int t=0;t<100;++t) {auto s=randomStage(rng,t);if(s.customers.size()<3)s=sample();
        const auto all=enumerateStage(s);
        for(auto strategy:strategies) {
            auto choices=candidates(all,strategy);BranchContext c{std::size_t(t),strategy,{}};
            for(int j=0;j<3&&!choices.empty();++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;c.decisions.push_back(a);}
            try {compare(s,c,1+t%2,rng);if(t<10)compare(s,c,8,rng);}
            catch(...){saveFailure(s,t);throw;}
        }
    }
}
void zero() {
    auto s=sample();s.originStart.remainingCapacity=100;
    for(auto& c:s.customers){c.location={0,0};c.demand=0;c.serviceTime=0;}
    for(auto& k:s.externalStarts){k.location={0,0};k.remainingCapacity=0;}
    std::mt19937 rng(4);for(auto strategy:strategies)compare(s,{0,strategy,{}},1,rng);
    auto d=std::make_shared<const StageData>(s);auto ng=makeNgState(d,1);const auto all=walks(*ng,{});
    check(std::any_of(all.begin(),all.end(),[](const auto& r){return hasRepeatedCustomers(r.route);}),"zero-resource cycles not exercised");
    for(const auto& r:all)check(r.route.customerSequence.size()<=s.customers.size(),"visit count cap");
}
void dominance() {
    auto s=sample();s.externalStarts.resize(1);s.originStart.remainingCapacity=10;
    s.customers.push_back({17,{2,0},0,0,90,0});for(auto& c:s.customers)c.demand=0;
    std::size_t checks=0,nontrivial=0;
    for(auto strategy:strategies) {
        BranchContext c{0,strategy,{ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},true}}};c=normalizeBranches(s,c);
        auto data=std::make_shared<const StageData>(s);auto ng=makeNgState(data,1);PreparedStage prepared(data,c);prepared.ng=ng;
        RmpDuals d;d.ng=ng;d.phase=RmpPhase::Cost;d.context=c;
        for(const auto& x:s.customers)d.customers[x.id]=2;
        d.externalStarts[3]=4;for(const auto& a:ngBranchRows(c))d.branches[a]=3;
        PricingOptions o;Budget budget{Clock::now(),o};PricingStatistics stats;Work w(prepared,s.originStart,d,budget,stats);
        std::vector<std::pair<std::vector<int>,std::size_t>> prefixes{{{},0}};
        for(std::size_t p=0;p<prefixes.size();++p) {
            const auto entry=prefixes[p];
            for(const auto& customer:s.customers)if(auto l=w.extend(entry.second,data->index.at(customer.id))) {
                auto seq=entry.first;seq.push_back(customer.id);prefixes.push_back({seq,w.retain(*l)});
            }
        }
        const auto all=walks(*ng,c);std::map<std::vector<int>,double> costs;
        for(const auto& r:all)if(!r.route.startKey)costs[r.route.customerSequence]=rc(r,d);
        for(const auto& a:prefixes)for(const auto& b:prefixes)if(w.dominates(w.labels[a.second],w.labels[b.second])) {
            for(const auto& [route,cost]:costs)if(route.size()>=b.first.size()&&std::equal(b.first.begin(),b.first.end(),route.begin())) {
                auto seq=a.first;seq.insert(seq.end(),route.begin()+b.first.size(),route.end());
                check(costs.contains(seq),"ng dominance loses suffix");check(costs.at(seq)<=cost+1e-7,"ng dominance increases rc");
                ++checks;if(a.first!=b.first)++nontrivial;
            }
        }
        auto a=w.labels[1],b=a;a.visits=4;b.visits=1;a.rc-=1;
        check(!w.dominates(a,b),"visit cap absent from dominance");
    }
    check(nontrivial>0,"no nontrivial ng dominance checked");std::cout<<"suffix checks="<<checks<<" nontrivial="<<nontrivial<<'\n';
}
void isolation() {
    auto d=std::make_shared<const StageData>(sample());auto ng=makeNgState(d,1);BranchContext c{0,BranchStrategy::StartDirectedArc,{}};
    DVRP_PricingController p(d,c);p.bindNg(ng);RmpDuals dual;dual.stageId=d->stage.stageId;dual.context=c;dual.ng=ng;dual.stamp={1,ng->revision};
    for(const auto& x:d->stage.customers)dual.customers[x.id]=15;for(const auto& k:d->stage.externalStarts)dual.externalStarts[k.startKey]=3;
    PricingOptions o;auto good=p.price(dual,o);check(good.status==PricingStatus::Complete,good.message);
    p.bindNg(fullNgState(*ng));check(p.price(dual,o).status==PricingStatus::Error,"stale ng evidence accepted");p.bindNg(ng);
    o.maxLabels=0;auto limited=p.price(dual,o);check(limited.status==PricingStatus::ResourceLimit&&limited.starts.empty()&&limited.candidates.empty(),"resource interruption claimed proof");
    o.maxLabels=200000;check(p.price(dual,o).status==PricingStatus::Complete,"failed workspace not reusable");
    o.timeLimitSeconds=0;check(p.price(dual,o).status==PricingStatus::TimeLimit,"zero time");
    o.timeLimitSeconds=60;o.backend=PricingBackend::BucketGraph;check(p.price(dual,o).status==PricingStatus::Complete,"bucket");o.maxGraphNodes=0;check(p.price(dual,o).status==PricingStatus::ResourceLimit,"cached graph budget ignored");
    p.bindContext({0,BranchStrategy::RyanFoster,{}});dual.context={0,BranchStrategy::RyanFoster,{}};check(p.price(dual,o).status==PricingStatus::Error,"RF ng accepted");
}
}
int main(int argc,char** argv){try{std::string test=argc>1?argv[1]:"memory";if(test=="memory")memory();else if(test=="random")random();else if(test=="zero")zero();else if(test=="dominance")dominance();else if(test=="isolation")isolation();else throw std::runtime_error("unknown test");std::cout<<test<<" passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
