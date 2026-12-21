// Independent score arithmetic and high-resolution midpoint integration oracle.
#include "branch_testing.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
using namespace RouteOpt::Application::DVRP;
namespace {
    void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
    void close(double a,double b,const char* why){check(std::isfinite(a) && std::isfinite(b) &&
        std::abs(a-b)<=1e-10*std::max({1.,std::abs(a),std::abs(b)}),why);}
    template<class F> void rejects(F f){bool caught=false;try{f();}catch(const std::invalid_argument&){caught=true;}check(caught,"invalid input accepted");}
    BranchCandidate candidate(int id,double flow=.5,int start=0){
        return {ArcDecision{{start,{ArcEndpointKind::Customer,id},{ArcEndpointKind::Customer,id+100}},false},flow};
    }
    BranchProbeSample sample(BranchCandidate c,bool side,double delta,ProbeLevel level=ProbeLevel::Lp,double parent=100){
        return {level,std::move(c),side,parent+delta,.01,true,{}};
    }
    void pair(BranchTestingState& state,const BranchCandidate& c,double a,double b,ProbeLevel level=ProbeLevel::Lp){
        check(state.record(sample(c,false,a,level),100),"down sample rejected");
        check(state.record(sample(c,true,b,level),100),"up sample rejected");
    }
    bool same(const BranchCandidate& a,const BranchCandidate& b){return a.decision==b.decision && a.flow==b.flow;}
    void options(){
        BranchTestingOptions o;validateBranchTestingOptions(o);
        check(!o.enabled && o.useHistory && o.useBkf && o.lpCandidates==30 && o.heuristicCandidates==3 &&
            o.exactCandidates==2 && o.nodeSeconds==2 && o.stageSeconds==10 && o.lpSeconds==.1 &&
            o.heuristicSeconds==.25 && o.exactSeconds==.5 && o.maxHeuristicIterations==20 &&
            o.maxExactIterations==100 && o.maxLabels==20000,"default options differ");
        std::size_t checked=0;
        for(int field=0;field<6;++field){auto bad=o;
            std::size_t* counts[]{&bad.lpCandidates,&bad.heuristicCandidates,&bad.exactCandidates,
                &bad.maxHeuristicIterations,&bad.maxExactIterations,&bad.maxLabels};
            *counts[field]=0;rejects([&]{validateBranchTestingOptions(bad);});++checked;
        }
        for(int field=0;field<5;++field)for(double value:{-1.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}){
            auto bad=o;double* times[]{&bad.nodeSeconds,&bad.stageSeconds,&bad.lpSeconds,&bad.heuristicSeconds,&bad.exactSeconds};
            *times[field]=value;rejects([&]{validateBranchTestingOptions(bad);});++checked;
        }
        o.nodeSeconds=o.stageSeconds=o.lpSeconds=o.heuristicSeconds=o.exactSeconds=0;validateBranchTestingOptions(o);
        rejects([]{BranchTestingState state(1,static_cast<BranchStrategy>(99));});
        std::cout<<"invalid_options="<<checked+1<<" defaults_and_zero_budgets=2\n";
    }
    void history(){
        const auto a=candidate(1,.2),b=candidate(2,.49),c=candidate(3,.48),d=candidate(4,.3),e=candidate(5,.51),f=candidate(6,.1);
        BranchTestingState state(17,BranchStrategy::StartDirectedArc);
        pair(state,a,10,20);pair(state,b,2,2);pair(state,c,4,4);pair(state,d,3,3);
        const std::vector<BranchCandidate> input{f,e,d,c,b,a};
        auto first=state.screen(input,4,true);
        check(first.size()==4 && same(first[0],a) && same(first[1],c) && same(first[2],e) && same(first[3],f),"historical/fractional half split or weighted score wrong");
        auto plain=state.screen(input,3,false);check(same(plain[0],b) && same(plain[1],e) && same(plain[2],c),"fractionality tie order changed");
        check(state.statistics().historyHits==2,"history hits count mismatch");
        // Exact only on one side must not combine with LP/heuristic on the other.
        pair(state,b,1,1,ProbeLevel::Heuristic);pair(state,c,2,2,ProbeLevel::Heuristic);
        check(state.record(sample(b,false,1000,ProbeLevel::Exact),100),"exact one-side record failed");
        auto ordered=state.screen(std::vector<BranchCandidate>{b,c},1,true);
        check(same(ordered.front(),c),"history incorrectly mixed levels");
        check(state.record(sample(b,true,1000,ProbeLevel::Exact),100),"exact other-side record failed");
        ordered=state.screen(std::vector<BranchCandidate>{c,b},1,true);check(same(ordered.front(),b),"exact history did not take priority");
        // Boolean is not part of candidate identity; stage and start key still are.
        auto yes=a;std::get<ArcDecision>(yes.decision).use=true;pair(state,yes,2000,2000,ProbeLevel::Exact);
        check(same(state.screen(std::vector<BranchCandidate>{a,b},1,true).front(),a),"decision boolean was not normalized");
        BranchTestingState fresh(18,BranchStrategy::StartDirectedArc);
        check(same(fresh.screen(std::vector<BranchCandidate>{a,b},1,true).front(),b) && fresh.statistics().samples==0,"history crossed stages");
        const auto differentStart=candidate(1,.2,77);
        const auto oldHits=state.statistics().historyHits;
        check(same(state.screen(std::vector<BranchCandidate>{differentStart,b},1,true).front(),differentStart) &&
            state.statistics().historyHits==oldHits,"unseen start was confused with recorded start");
        BranchTestingState differentStrategy(17,BranchStrategy::AggregatedDirectedArc);
        check(same(differentStrategy.screen(std::vector<BranchCandidate>{a,b},1,true).front(),b),"history crossed strategies");
        BranchTestingState zero(17,BranchStrategy::StartDirectedArc);const auto za=candidate(10),zb=candidate(11);
        pair(zero,za,100,1);for(int i=0;i<100;++i)check(zero.record(sample(za,false,0),100),"zero observation ignored");
        pair(zero,zb,2,1);
        check(same(zero.screen(std::vector<BranchCandidate>{za,zb},1,true).front(),zb),"zero observations did not reduce mean");
        check(zero.record(sample(za,false,-5e-7),100),"tiny decline not treated as zero");
        auto bad=sample(za,false,-1e-3);check(!zero.record(bad,100),"significant decline entered history");
        bad=sample(za,false,99);bad.completed=false;check(!zero.record(bad,100),"unfinished sample entered history");
        bad.completed=true;bad.objective=std::numeric_limits<double>::infinity();check(!zero.record(bad,100),"infinite sample entered history");
        check(!zero.record(sample(za,false,1),std::numeric_limits<double>::quiet_NaN()),"invalid parent entered history");
        rejects([&]{state.screen(std::vector<BranchCandidate>{a,a},1,true);});
        auto integer=a;integer.flow=1;rejects([&]{state.screen(std::vector<BranchCandidate>{integer},1,true);});
        BranchTestingState rf(17,BranchStrategy::RyanFoster);
        BranchCandidate rc{RfDecision{{RfElementKind::Customer,1},{RfElementKind::ExternalStart,1},false},.4};
        pair(rf,rc,1,1);check(rf.screen(std::vector<BranchCandidate>{rc},1,true).size()==1,"RF key unsupported");
        rejects([&]{state.screen(std::vector<BranchCandidate>{rc},1,true);});
        std::cout<<"history_modes=3 zero_lifts=101 isolation_stage_strategy_start=3\n";
    }
    void rank(){
        const auto a=candidate(1),b=candidate(2),c=candidate(3),d=candidate(4);
        const std::vector<BranchCandidate> candidates{a,b,c,d};
        BranchTestingState state(1,BranchStrategy::StartDirectedArc);
        std::vector<BranchProbeSample> samples{sample(a,false,1e6),sample(b,false,1),sample(b,true,4),
            sample(c,false,2),sample(c,true,2),sample(d,false,1),sample(d,true,10)};
        auto missing=sample(a,true,1e6);missing.completed=false;samples.push_back(missing);
        auto ranked=state.rank(candidates,samples,100,4);
        {
            BranchTestingState balanced(1,BranchStrategy::StartDirectedArc);
            const std::vector<BranchProbeSample> noisy{sample(a,false,1000),sample(a,true,1),
                sample(b,false,3),sample(b,true,3),sample(c,false,2),sample(c,true,2),sample(d,false,2000)};
            check(same(state.rank(candidates,noisy,100,4).front(),a),"raw score control");
            const auto chosen=balanced.rankRouteOpt(candidates,noisy,100);
            check(same(chosen.front(),b)&&same(chosen.back(),d),"unbalanced side not capped or partial pair scored");
            check(*noisy.front().objective==1100 && balanced.statistics().samples==6,"raw LP changed or partial history recorded");
        }
        check(same(ranked[0],d) && same(ranked[1],b) && same(ranked[2],c) && same(ranked[3],a),"paired ranking or stable ties wrong");
        auto none=state.rank(candidates,{},100,3);for(std::size_t i=0;i<none.size();++i)check(same(none[i],candidates[i]),"incomplete order changed");
        auto bad=samples;bad.front().level=ProbeLevel::Exact;rejects([&]{state.rank(candidates,bad,100,4);});
        bad=samples;bad.front().candidate.flow=.3;rejects([&]{state.rank(candidates,bad,100,4);});
        bad=samples;bad.push_back(samples[1]);rejects([&]{state.rank(candidates,bad,100,4);});
        // Finite negative lift can be caused by a weaker relaxation: ranking may
        // clamp it, but neither this score nor its huge paired lift is a bound.
        samples={sample(a,false,-100),sample(a,true,1e12),sample(b,false,1),sample(b,true,1)};
        check(same(state.rank(std::vector<BranchCandidate>{b,a},samples,100,2).front(),a),"documented negative rank floor changed");
        samples={sample(a,false,1e200,ProbeLevel::Lp,0),sample(a,true,1e200,ProbeLevel::Lp,0),
            sample(b,false,1e180,ProbeLevel::Lp,0),sample(b,true,1e180,ProbeLevel::Lp,0)};
        check(same(state.rank(std::vector<BranchCandidate>{b,a},samples,0,2).front(),a),"product overflow changed ranking");
        samples.front().objective=std::numeric_limits<double>::quiet_NaN();
        check(same(state.rank(std::vector<BranchCandidate>{a,b},samples,0,2).front(),b),"nonfinite side became a paired score");
        check(state.statistics().samples==0,"ranking unexpectedly trained history");
        std::cout<<"ranking_complete_partial_ties=1 invalid_sets=3 numeric_edges=3\n";
    }
    // Independent midpoint quadrature, 4096 panels (not the production Simpson
    // weights or log implementation). Kept separate from all scoring functions.
    long double referenceCost(long double omega,long double alpha,long double beta,std::size_t k){
        constexpr int panels=4096;long double sum=0;
        for(int i=0;i<panels;++i){const long double x=(i+.5L)/panels;
            sum+=static_cast<long double>(k)*std::pow(x,static_cast<long double>(k)-1)*
                std::pow(2.L,beta/(alpha*x+1-alpha));}
        return (omega+k)*sum/panels;
    }
    void bkf(){
        {
            BranchTestingState aligned(1,BranchStrategy::AggregatedUndirectedEdge);
            const auto first=aligned.bestK(ProbeLevel::Lp,130,60,{},0,100);
            const auto second=aligned.bestK(ProbeLevel::Lp,130,60,{},0,100);
            const auto heuristic=aligned.bestK(ProbeLevel::Heuristic,100,3,{},0,4);
            const auto later=aligned.bestK(ProbeLevel::Heuristic,100,3,{},0,4);
            check(first.count==100 && second.count==60 && heuristic.count==4 && later.count==3,
                  "calibration N and fallback M must be distinct");
            close(first.alpha,.6,"LP calibration fraction");
            close(heuristic.alpha,.75,"heuristic calibration fraction");
            BranchTestingState small(1,BranchStrategy::AggregatedUndirectedEdge);
            const auto fewer=small.bestK(ProbeLevel::Lp,18,60,{},0,100);
            check(fewer.count==18,"calibration cannot exceed the actual candidate pool");
            close(fewer.alpha,.6,"changing availability changed the calibration ratio");
        }
        {
            BranchTestingState s(1,BranchStrategy::AggregatedUndirectedEdge);
            s.observeRouteOptTimes(10.,{8.,4.,2.},{8,2,2});
            s.observeRouteOptTimes(8.,{6.,0.,0.},{4,0,0});
            const auto& stats=s.statistics();
            close(stats.sideTime[0],1.25,"BKF must average per-node side costs");
            close(stats.sideTime[1],2.,"skipped layer lost its previous time");
            close(stats.nodeTime[0],10.5,"LP layer must charge half the other layers");
            close(stats.nodeTime[1],13.,"heuristic layer used its own cost twice");
        }
        const auto level=ProbeLevel::Lp;std::size_t cases=0;
        for(std::size_t cap:{8u,16u,24u})for(bool fullPool:{false,true})for(double omega:{1.,8.,64.})for(double beta:{.25,2.,6.,12.}){
            BranchTestingState state(1,BranchStrategy::StartDirectedArc);
            state.observeNode(8,1,false,4,.5,omega);state.observeNode(18,1,true,4,.5,omega);
            close(state.statistics().rBest,9.6,"directional geometric mean or selection correction wrong");
            state.observeTesting(level,2,2);
            const std::size_t available=fullPool?cap:2*cap;const double alpha=fullPool?.8:.5;
            const double lower=100,upper=lower+state.statistics().rBest*beta;
            const auto first=state.bestK(level,available,cap,upper,lower);check(first.count==cap && !first.adapted,"first BKF call was not fixed");
            auto choice=state.bestK(level,available,cap,upper,lower);close(choice.alpha,alpha,"BKF alpha differs");
            std::size_t expected=1;long double best=std::numeric_limits<long double>::infinity();
            for(std::size_t k=1;k<=cap;++k){const auto value=referenceCost(omega,alpha,beta,k);if(value<best){best=value;expected=k;}}
            // Near a numerical tie, any winner within a stringent relative cost
            // margin is acceptable: BKF is an approximate time policy, not proof.
            const auto actual=referenceCost(omega,alpha,beta,choice.count);
            check(choice.count==expected || actual<=best*(1+2e-5L),"BKF disagrees with high-resolution independent integral");
            check(choice.count>=1 && choice.count<=std::min(cap,available),"BKF count outside candidate range");++cases;
        }
        BranchTestingState state(3,BranchStrategy::StartDirectedArc);
        check(state.bestK(level,20,30,{},0).count==20,"missing UB first fallback");
        check(state.bestK(level,20,30,100,0).count==20,"missing sample fallback");
        state.observeNode(8,1,false,4,.5,2);state.observeTesting(level,1,1);
        check(state.bestK(level,20,10,{},0).count==10,"missing UB fallback");
        check(state.bestK(level,20,10,std::numeric_limits<double>::infinity(),0).count==10,"infinite UB fallback");
        check(state.bestK(level,20,10,std::numeric_limits<double>::quiet_NaN(),0).count==10,"NaN UB fallback");
        check(state.bestK(level,20,10,1e300,-1e300).count==10,"large beta fallback");
        state.observeF(20);state.observeF(-1);state.observeF(std::numeric_limits<double>::infinity());close(state.statistics().f,20,"invalid f observation changed gap");
        check(state.bestK(level,20,10,10,0).count==1,"zero beta did not select one");
        check(state.bestK(level,0,10,10,0).count==0,"empty pool count");
        check(state.bestK(level,20,0,10,0).count==0,"zero cap count");
        check(state.bestK(level,5000,5000,10,0).count==5000,"numerical work cap did not fall back");
        const auto before=state.statistics().testingPairs[0];state.observeTesting(level,1,0);state.observeTesting(level,-1,2);
        check(state.statistics().testingPairs[0]==before,"invalid test time/count observed");
        BranchTestingState tiny(4,BranchStrategy::StartDirectedArc);tiny.observeNode(1,1,false,1,.5,1e300);tiny.observeTesting(level,1e-300,1);
        (void)tiny.bestK(level,20,10,100,0);check(tiny.bestK(level,20,10,100,0).count==10,"overflowing omega not rejected");
        BranchTestingState depth(5,BranchStrategy::StartDirectedArc);
        depth.observeNode(4,2,false,1,0,1);depth.observeNode(9,2,true,1,0,1);close(depth.statistics().rBest,4.32,"complete depth mean");
        depth.observeNode(100,3,false,1,0,1);close(depth.statistics().rBest,4.32,"missing direction did not borrow complete depth");
        depth.observeNode(1,4,false,1,0,1);depth.observeNode(4,4,true,1,0,1);close(depth.statistics().rBest,1.44,"new complete depth not used");
        depth.observeNode(100,5,false,1,0,1);close(depth.statistics().rBest,1.44,"missing direction did not select smallest complete depth");
        const auto old=depth.statistics().rBest;depth.observeNode(-1,4,true,1,0,1);close(depth.statistics().rBest,old,"negative actual lift changed rBest");
        depth.observeNode(0,4,true,1,0,1);check(depth.statistics().rBest<old,"zero actual lift was discarded");
        std::cout<<"independent_integral_cases="<<cases<<" numeric_boundary_cases=14 depth_direction_cases=6\n";
    }
}
int main(int argc,char** argv){
    try{if(argc!=2)throw std::runtime_error("expected options/history/rank/bkf");const std::string name=argv[1];
        if(name=="options")options();else if(name=="history")history();else if(name=="rank")rank();else if(name=="bkf")bkf();
        else throw std::runtime_error("unknown mode");return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
