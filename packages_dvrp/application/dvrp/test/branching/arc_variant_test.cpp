// Independent exhaustive pricing minima and prefix/suffix dominance tests.
#include "pricing_internal.hpp"
#include "arc_variant_oracle.hpp"
#include <iostream>
#include <functional>
using namespace ArcOracle;
using namespace RouteOpt::Application::DVRP::PricingDetail;
namespace {
constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
RmpDuals duals(const StageProblem& s,const BranchContext& c,RmpPhase phase){RmpDuals d;d.stageId=s.stageId;d.modelRevision=3;d.phase=phase;d.context=c;
    for(const auto& x:s.customers)d.customers[x.id]=phase==RmpPhase::Cost?12+x.id%5:1;for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=3;return d;}
std::size_t calls=0;
void compare(const StageProblem& s,BranchContext ctx){ctx=normalizeBranches(s,ctx);const auto all=enumerateStage(s);
    for(const auto& r:all.routes())check(routeAllowed(r.route,ctx)==allowed(r.route,ctx),"production filtering differs from oracle");
    DVRP_PricingController controller(s,ctx);
    for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost})for(auto backend:backends){auto d=duals(s,ctx,phase);PricingOptions o;o.backend=backend;o.bucketCount=7;
        auto p=controller.price(d,o);++calls;check(p.status==PricingStatus::Complete,p.message);check(p.starts.size()==s.externalStarts.size()+1,"missing starts");
        for(const auto& k:p.starts){double best=INF;for(const auto& r:all.routes())if(r.route.startKey==k.startKey&&allowed(r.route,ctx)){
            double rc=phase==RmpPhase::Cost?r.cost:0;for(int id:r.route.customerSequence)rc-=d.customers.at(id);if(k.startKey)rc-=d.externalStarts.at(k.startKey);best=std::min(best,rc);}
            check(k.hasFeasibleRoute==std::isfinite(best),"feasibility mismatch");if(k.hasFeasibleRoute)close(*k.minimumReducedCost,best,"minimum rc mismatch");}
        for(auto level:{PricingLevel::Light,PricingLevel::Heavy}){o.level=level;p=controller.price(d,o);check(p.status==PricingStatus::HeuristicFinished||p.status==PricingStatus::HeuristicLimit,p.message);
            check(p.starts.empty(),"heuristic publishes proof");for(const auto& r:p.candidates){check(allowed(r.route,ctx),"illegal heuristic route");auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& q){return q.route.startKey==r.route.startKey&&q.route.customerSequence==r.route.customerSequence;});check(it!=all.routes().end(),"heuristic route infeasible");}}
    }
}
void flows(){auto s=sample();s.customers.resize(2);s.externalStarts.resize(1);
    for(auto strategy:strategies){BranchContext c{0,strategy,{}};RmpLpResult lp;lp.stageId=s.stageId;lp.modelRevision=3;lp.phase=RmpPhase::Cost;lp.status=RmpLpStatus::OptimalRmp;
        lp.context=c;lp.artificialSum=0;lp.objective=25;lp.lambda={.5,.5,.5};lp.duals=duals(s,c,lp.phase);
        std::vector<RmpColumn> cols{{0,{3,{3,5}},20,0},{1,{0,{5,3}},20,1},{2,{3,{}},10,2}};
        auto selection=selectCandidate(s,c,lp,cols);check(selection.status==BranchSelectionStatus::CandidateFound,"lost boundary candidate");
        for(const auto& candidate:selection.candidates){const auto& a=std::get<ArcDecision>(candidate.decision);double expected=0;for(int j=0;j<3;++j)expected+=coefficient(cols[j].route,a,strategy)*lp.lambda[j];close(candidate.flow,expected,"flow projection");}
        if(strategy==BranchStrategy::AggregatedUndirectedEdge)for(const auto& candidate:selection.candidates){auto a=std::get<ArcDecision>(candidate.decision);check(a.arc.from.kind!=ArcEndpointKind::Customer||a.arc.to.kind!=ArcEndpointKind::Customer,"integer customer edge chosen");}
        auto children=makeChildren(s,c,selection,1,2);check(children.first.decisions.size()==1&&children.second.decisions.size()==1,"children");
        auto reversed=c;reversed.decisions={ArcDecision{{aggregate(strategy)?-1:3,C(5),C(3)},true}};auto n=normalizeBranches(s,reversed);
        if(undirected(strategy))check(std::get<ArcDecision>(n.decisions[0]).arc.from==C(3),"noncanonical undirected key");
        auto bad=c;bad.decisions={ArcDecision{{-1,S,C(3)},true}};bool rejected=false;try{normalizeBranches(s,bad);}catch(const std::exception&){rejected=true;}check(rejected,"merged sources accepted");
        bad=c;bad.decisions={ArcDecision{{0,S,D},true}};rejected=false;try{normalizeBranches(s,bad);}catch(const std::exception&){rejected=true;}check(rejected,"empty origin accepted");
    }
}
void rules(){auto s=sample();for(auto strategy:strategies){const auto choices=candidates(enumerateStage(s),strategy);
    for(auto edge:choices)for(bool use:{false,true}){edge.use=use;compare(s,{0,strategy,{edge}});}
    const int k=aggregate(strategy)?-1:3;compare(s,{0,strategy,{ArcDecision{{k,C(3),C(5)},true},ArcDecision{{k,C(5),C(8)},true}}});
    compare(s,{0,strategy,{ArcDecision{{k,C(3),C(5)},true},ArcDecision{{k,C(3),C(5)},false}}});
    compare(s,{0,strategy,{ArcDecision{{k,C(3),C(5)},true},ArcDecision{{k,C(5),C(8)},true},ArcDecision{{k,C(8),C(3)},true}}});
    auto degreeThree=s;degreeThree.customers.push_back({11,{2,0},1,0,80,0});
    compare(degreeThree,{0,strategy,{ArcDecision{{k,C(3),C(5)},true},ArcDecision{{k,C(3),C(8)},true},ArcDecision{{k,C(3),C(11)},true}}});
}}
void random(){std::mt19937 rng(20261111);for(int t=0;t<100;++t){auto s=randomStage(rng,t);try{const auto all=enumerateStage(s);for(auto strategy:strategies){auto choices=candidates(all,strategy);BranchContext c{0,strategy,{}};
    for(unsigned j=0,n=rng()%5;j<n&&!choices.empty();++j){auto a=choices[rng()%choices.size()];a.use=rng()%2;c.decisions.push_back(a);}compare(s,c);}}
    catch(const std::exception& e){saveFailure(s,t);throw std::runtime_error("trial="+std::to_string(t)+" "+e.what());}}}
void dominance(){auto s=sample();s.originStart.remainingCapacity=4;s.customers.push_back({11,{2,0},1,0,80,0});for(auto strategy:{BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedUndirectedEdge}){
    BranchContext c{0,strategy,{ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},true}}};c=normalizeBranches(s,c);PreparedStage data(s,c);auto d=duals(s,c,RmpPhase::Cost);for(auto& [id,value]:d.customers)value=0;
    PricingOptions o;Budget budget{Clock::now(),o};PricingStatistics stats;Work w(data,s.originStart,d,budget,stats);
    auto first=w.extend(0,data.index.at(3));check(first&&first->pendingNext==data.index.at(5),"missing pending neighbor");auto id=w.retain(*first);
    check(!w.extend(id,data.index.at(8)),"left unfinished neighbor");w.complete(id);check(w.bestLabel==NO_LABEL,"returned before neighbor");
    auto after=w.extend(id,data.index.at(5));check(after&&after->pendingNext==-1,"neighbor not discharged");
    auto a=*first,b=a;b.pendingNext=-1;for(auto level:{PricingLevel::Exact,PricingLevel::Light,PricingLevel::Heavy}){o.level=level;check(!w.dominates(a,b)&&!w.dominates(b,a),"different obligations dominated");}o.level=PricingLevel::Exact;
    std::vector<std::pair<std::vector<int>,std::size_t>> prefixes{{{},0}};
    for(std::size_t pos=0;pos<prefixes.size();++pos){const auto entry=prefixes[pos];for(const auto& customer:s.customers){auto label=w.extend(entry.second,data.index.at(customer.id));if(label){auto seq=entry.first;seq.push_back(customer.id);prefixes.push_back({seq,w.retain(*label)});}}}
    const auto all=enumerateStage(s);std::size_t checked=0,nontrivial=0;
    for(const auto& pa:prefixes)for(const auto& pb:prefixes)if(w.dominates(w.labels[pa.second],w.labels[pb.second])){
        for(const auto& route:all.routes())if(route.route.startKey==0&&allowed(route.route,c)&&route.route.customerSequence.size()>=pb.first.size()&&std::equal(pb.first.begin(),pb.first.end(),route.route.customerSequence.begin())){
            auto seq=pa.first;seq.insert(seq.end(),route.route.customerSequence.begin()+pb.first.size(),route.route.customerSequence.end());
            auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& r){return r.route.startKey==0&&r.route.customerSequence==seq&&allowed(r.route,c);});check(it!=all.routes().end(),"dominance loses feasible suffix");
            check(it->cost<=route.cost+1e-7,"dominating suffix has worse reduced cost (zero customer duals)");++checked;if(pa.first!=pb.first)++nontrivial;
        }}check(nontrivial>0,"no nontrivial suffix examined");
    std::cout<<"suffix checks="<<checked<<" nontrivial="<<nontrivial<<'\n';
}}
void isolation(){auto s=sample();for(auto strategy:strategies){BranchContext yes{7,strategy,{ArcDecision{{aggregate(strategy)?-1:3,C(3),C(5)},true}}},no=yes;std::get<ArcDecision>(no.decisions[0]).use=false;
    DVRP_PricingController shared(s);for(auto ctx:{yes,no,yes}){ctx=normalizeBranches(s,ctx);shared.bindContext(ctx);auto d=duals(s,ctx,RmpPhase::Cost);PricingOptions o;o.backend=PricingBackend::BucketGraph;
        auto cached=shared.price(d,o);o.cacheBucketGraph=false;auto fresh=DVRP_PricingController(s,ctx).price(d,o);check(cached.status==PricingStatus::Complete&&fresh.status==PricingStatus::Complete,"reuse incomplete");
        for(std::size_t i=0;i<cached.starts.size();++i){check(cached.starts[i].hasFeasibleRoute==fresh.starts[i].hasFeasibleRoute,"sibling contamination");if(cached.starts[i].hasFeasibleRoute)close(*cached.starts[i].minimumReducedCost,*fresh.starts[i].minimumReducedCost);}
        o.timeLimitSeconds=0;check(shared.price(d,o).status==PricingStatus::TimeLimit,"zero time");o.timeLimitSeconds=60;o.maxLabels=0;check(shared.price(d,o).status==PricingStatus::ResourceLimit,"label budget");
        o.maxLabels=200000;o.maxGraphNodes=0;check(shared.price(d,o).status==PricingStatus::ResourceLimit,"graph budget");o.maxGraphNodes=1000000;check(shared.price(d,o).status==PricingStatus::Complete,"retry corrupted workspace");
    }}
}
}
int main(int argc,char** argv){try{check(argc==2,"case required");std::string name=argv[1];if(name=="flows")flows();else if(name=="rules")rules();else if(name=="random")random();else if(name=="dominance")dominance();else if(name=="isolation")isolation();else throw std::runtime_error("unknown case");std::cout<<"exact pricing calls="<<calls<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
