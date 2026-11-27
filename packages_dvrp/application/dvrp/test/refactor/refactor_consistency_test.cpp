// Independent route universe supplies only expected answers, never production columns.
// Compile this SAME harness against frozen sources with DVRP_FROZEN_BASELINE for old/new comparison.
#include "bp_controller.hpp"
#include "stage_reference.hpp"
#ifndef DVRP_FROZEN_BASELINE
#include "../cuts/cut_test_support.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <fstream>
#include <sstream>
using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::Testing;
namespace {
void check(bool b,const std::string& m){if(!b)throw std::runtime_error(m);}
void close(double a,double b){check(std::isfinite(a)&&std::isfinite(b)&&std::abs(a-b)<1e-6,"oracle value mismatch");}
std::size_t solves=0;
void saveFailure(const StageProblem& s,int trial,int strategy,int backend,int mask){
    std::ofstream out("refactor-failure-20261109-"+std::to_string(trial)+"-"+std::to_string(strategy)+"-"+std::to_string(backend)+"-"+std::to_string(mask)+".txt");
    out<<std::setprecision(17)<<"seed 20261109 trial "<<trial<<" strategy "<<strategy<<" backend "<<backend<<" mask "<<mask<<'\n'
       <<"stage "<<s.stageId<<' '<<s.currentTime<<' '<<s.fixedCostAfterTau<<'\n';
    auto start=[&](const StartSpec& k){out<<"start "<<k.startKey<<' '<<int(k.kind)<<' '<<k.locationCustomerId<<' '<<k.location.x<<' '<<k.location.y<<' '<<k.startTime<<' '<<k.remainingCapacity<<'\n';};
    start(s.originStart);for(const auto& k:s.externalStarts)start(k);
    for(const auto& c:s.customers)out<<"customer "<<c.id<<' '<<c.location.x<<' '<<c.location.y<<' '<<c.demand<<' '<<c.readyTime<<' '<<c.dueDate<<' '<<c.serviceTime<<'\n';
    out<<"return "<<s.returnDepot.location.x<<' '<<s.returnDepot.location.y<<' '<<s.returnDepot.deadline<<'\n';
}
void audit(const StageProblem& s,const EnumeratedStage& all,const MipReferenceResult& mip,const BpResult& r){
    if(mip.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,r.message);return;}
    check(mip.solution.status==SolveStatus::Optimal,"MIP oracle incomplete");
    check(r.status==BpStatus::Optimal,r.message);check(r.incumbent&&r.upperBound&&r.lowerBound,"missing proof");
    close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-8,"invalid lower bound");
    std::map<int,int> served,starts;double cost=0;
    for(const auto& c:s.customers)served[c.id]=0;for(const auto& k:s.externalStarts)starts[k.startKey]=0;
    for(const auto& route:r.incumbent->routes){
        auto it=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& x){return x.route.startKey==route.startKey&&x.route.customerSequence==route.customerSequence;});
        check(it!=all.routes().end(),"route not in independent feasible universe");cost+=it->cost;
        for(int id:route.customerSequence)++served.at(id);if(route.startKey)++starts.at(route.startKey);
    }
    for(auto [id,n]:served)check(n==1,"customer coverage");for(auto [id,n]:starts)check(n==1,"external coverage");
    close(cost,*r.upperBound);close(cost+s.fixedCostAfterTau,*r.totalUpperBound);
}
void matrix(const StageProblem& s,int trial){
    auto all=enumerateStage(s);auto mip=solveFullMip(all);auto lp=solveFullLp(all);
#ifdef DVRP_FROZEN_BASELINE
    constexpr int profiles=1;
#else
    constexpr int profiles=8;
#endif
    for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc})
    for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(int mask=0;mask<profiles;++mask){
        BpOptions options(strategy,backend);
#ifndef DVRP_FROZEN_BASELINE
        options.inheritParentRoutes=(mask&1)!=0;options.nodeCg.pricing.cacheBucketGraph=(mask&2)!=0;
        options.nodeCg.pricing.maxNegativeRoutesPerStart=(mask&4)?16:1;
#endif
        auto r=DVRP_BpController{}.solve(s,options);
        try{audit(s,all,mip,r);
            if(lp.status==LpReferenceStatus::Optimal && !r.nodes.empty() && r.nodes.front().lpObjective)
                close(*r.nodes.front().lpObjective,*lp.routeCost);
#ifndef DVRP_FROZEN_BASELINE
            check(r.solverResources.environmentsCreated==r.solverResources.environmentsDestroyed,"env leak");
            check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"model leak");
            if(!options.inheritParentRoutes)check(r.inheritedColumns==0,"disabled inheritance used");
            if(backend==PricingBackend::PlainLabeling)check(r.pricingStatistics.graphBuilds==0,"plain built graph");
#endif
        }catch(const std::exception& e){saveFailure(s,trial,int(strategy),int(backend),mask);throw std::runtime_error("seed=20261109 trial="+std::to_string(trial)+" strategy="+std::to_string(int(strategy))+" backend="+std::to_string(int(backend))+" mask="+std::to_string(mask)+" "+e.what());}
        ++solves;std::cout<<"CASE "<<trial<<' '<<int(strategy)<<' '<<int(backend)<<' '<<mask<<' '<<bpStatusName(r.status)<<' '<<std::setprecision(16)<<r.upperBound.value_or(-1)<<'\n';
    }
}
StageProblem base(){StageProblem s;s.stageId=7;s.originStart={0,StartKind::Origin,0,{0,0},0,2};s.returnDepot={{0,0},100};return s;}
void randomCases(){std::mt19937 rng(20261109);
    for(int t=0;t<100;++t){auto s=base();s.originStart.remainingCapacity=1+rng()%4;
        for(unsigned j=0,n=rng()%6;j<n;++j)s.customers.push_back({int(3+j*11),{double(rng()%12),double(rng()%8)},double(rng()%2),double(rng()%5),double(8+rng()%70),double(rng()%3)});
        for(unsigned j=0,n=rng()%4;j<n;++j)s.externalStarts.push_back({int(3+23*j),StartKind::External,int(100+j),{double(rng()%10),double(rng()%6)},double(rng()%8),double(rng()%(unsigned(s.originStart.remainingCapacity)+1))});
        s.fixedCostAfterTau=double(t%9)*.17;matrix(s,t);
    }
}
void fixtures(){auto s=base();s.customers={{3,{10,0},1,0,90,0},{8,{10,0},1,0,90,0},{17,{10,0},1,0,90,0}};matrix(s,100);
    s.externalStarts={{3,StartKind::External,99,{9,0},3,2},{42,StartKind::External,98,{0,0},0,0}};matrix(s,101);
    s.customers[0].dueDate=1;matrix(s,102);s.customers.clear();matrix(s,103);s.externalStarts.clear();matrix(s,104);
}
StageProblem performanceStage(const std::string& path){
    StageProblem s=base();s.originStart.remainingCapacity=0;
    if(path=="external20") {
        s.originStart.remainingCapacity=1;
        for(int i=0;i<20;++i)s.customers.push_back({100+2*i,{1,0},1,0,90,0});
        for(int k=0;k<6;++k)s.externalStarts.push_back({200+k,StartKind::External,900+k,{0,0},10,0});
    } else {
        std::ifstream file(path);check(bool(file),"cannot open performance input");std::string line;
        while(std::getline(file,line)){
            // Test-only frozen stage records, not an extension of the production TXT reader.
            if(line.starts_with("START ")) {std::istringstream row(line.substr(6));StartSpec k;
                k.kind=StartKind::External;check(bool(row>>k.startKey>>k.locationCustomerId>>k.location.x>>k.location.y>>k.startTime>>k.remainingCapacity),"invalid START record");
                s.externalStarts.push_back(k);continue;}
            std::istringstream row(line);std::vector<double> v;double x;
            while(row>>x)v.push_back(x);
            if(v.size()==2)s.originStart.remainingCapacity=v[1];
            if(v.size()!=8)continue;
            check(v[7]==0,"performance fixture must be static");
            if(v[0]==0){s.originStart.location={v[1],v[2]};s.returnDepot={{v[1],v[2]},v[5]};}
            else s.customers.push_back({int(v[0]),{v[1],v[2]},v[3],v[4],v[5],v[6]});
        }
    }
    return s;
}
#ifndef DVRP_FROZEN_BASELINE
// Freeze ONE actual RMP dual/ng/cut snapshot; replay all variants against it.
// Route checking below uses original IDs and independent full-sequence formulas.
int snapshotPerformance(int argc,char** argv) {
    check(argc==4,"snapshot-bidirectional file seconds");const auto s=performanceStage(argv[2]);
    const double seconds=std::stod(argv[3]);check(seconds>0&&seconds<=300,"snapshot budget 0..300");
    StageSolveSession session(s);RootCgOptions cg(PricingBackend::PlainLabeling);
    cg.timeLimitSeconds=std::min(5.,seconds);cg.pricing.timeLimitSeconds=cg.timeLimitSeconds;
    cg.rmp.timeLimitSeconds=cg.timeLimitSeconds;cg.ng.enabled=true;cg.ng.initialSize=8;
    cg.useHeuristicPricing=true;cg.cuts.mode=CutMode::Both;cg.maxIterations=60;
    auto root=DVRP_NodeSolver{}.solve(session,NodeState{{0,BranchStrategy::StartDirectedArc,{}}},cg);
    check(root.snapshot&&root.snapshot->lp.duals,"no LP snapshot available");const auto d=*root.snapshot->lp.duals;
    std::cout<<std::unitbuf<<std::setprecision(17)<<"SNAPSHOT phase="<<int(d.phase)<<" revision="<<d.modelRevision
        <<" customers="<<s.customers.size()<<" starts="<<1+s.externalStarts.size()<<" cuts="<<(d.cuts?d.cuts->definitions.size():0)<<'\n';
    for(const auto& [id,value]:d.customers)std::cout<<"DUAL customer="<<id<<" value="<<value<<'\n';
    for(const auto& [id,value]:d.externalStarts)std::cout<<"DUAL start="<<id<<" value="<<value<<'\n';
    if(d.ng)for(std::size_t i=1;i<d.ng->neighborhoods.size();++i)std::cout<<"NG local="<<i<<" bits="<<d.ng->neighborhoods[i]<<'\n';
    if(d.cuts)for(const auto& c:d.cuts->definitions){std::cout<<"CUT id="<<c.id<<" family="<<int(c.family)<<" denominator="<<c.denominator<<" dual="<<d.cutDuals.at(c.id)<<" base=";
        for(int i:c.customers)std::cout<<i<<',';std::cout<<" weights=";for(int w:c.multipliers)std::cout<<w<<',';std::cout<<" memory=";for(int i:c.memory)std::cout<<i<<',';std::cout<<'\n';}
    std::optional<std::vector<StartPricingResult>> reference;
    auto verify=[&](const PricedRoute& r){
        const StartSpec* k=&s.originStart;for(const auto& x:s.externalStarts)if(x.startKey==r.route.startKey)k=&x;
        check(k->startKey==r.route.startKey,"unknown start");check(k->startKey||!r.route.customerSequence.empty(),"empty origin");
        check(!d.ng||NgOracle::allowedWalk(r.route,*d.ng,d.context),"invalid ng/branch witness");
        double t=k->startTime,q=0,cost=0;auto pos=k->location;
        for(int id:r.route.customerSequence){const auto it=std::find_if(s.customers.begin(),s.customers.end(),[&](const auto& c){return c.id==id;});check(it!=s.customers.end(),"unknown customer");
            const double arc=NgOracle::distance(pos,it->location);cost+=arc;t=std::max(t+arc,it->readyTime);q+=it->demand;
            check(t<=it->dueDate+1e-6&&q<=k->remainingCapacity+1e-6,"route resources");t+=it->serviceTime;pos=it->location;}
        const double home=NgOracle::distance(pos,s.returnDepot.location);cost+=home;check(t+home<=s.returnDepot.deadline+1e-6,"return deadline");
        close(cost,r.cost);close(CutTest::mixedRc({r.route,cost},d),r.reducedCost);
    };
    for(int repeat=0;repeat<3;++repeat)for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})
        for(int mode=0;mode<(s.externalStarts.empty()?2:3);++mode) {
            DVRP_PricingController p(session.data(),d.context);p.bindNg(d.ng);p.bindCuts(d.cuts);
            PricingOptions o;o.backend=backend;o.timeLimitSeconds=seconds;o.maxLabels=4000000;o.maxNegativeRoutesPerStart=16;
            o.direction=mode?PricingDirection::Bidirectional:PricingDirection::Forward;o.shareBackwardLabels=mode!=2;
            auto r=p.price(d,o);check(r.status!=PricingStatus::Error,r.message);
            std::cout<<"KERNEL repeat="<<repeat<<" backend="<<int(backend)<<" mode="<<mode<<" status="<<int(r.status)
                <<" seconds="<<r.seconds<<" labels="<<r.statistics.generatedLabels<<" dominance="<<r.statistics.dominanceChecks
                <<" forward="<<r.statistics.forwardLabels<<" backward="<<r.statistics.backwardLabels<<" groups="<<r.statistics.backwardGroups
                <<" reused="<<r.statistics.backwardReuseStarts<<" joins="<<r.statistics.joinChecks<<" join_seconds="<<r.statistics.joinSeconds<<'\n';
            if(r.status!=PricingStatus::Complete){check(r.starts.empty()&&r.candidates.empty(),"partial evidence");continue;}
            for(const auto& a:r.starts){std::cout<<"MIN start="<<a.startKey<<" value="<<a.minimumReducedCost.value_or(1e100)<<'\n';if(a.bestRoute)verify(*a.bestRoute);}
            for(const auto& a:r.candidates)verify(a);
            if(reference)for(std::size_t i=0;i<r.starts.size();++i){check(r.starts[i].hasFeasibleRoute==reference->at(i).hasFeasibleRoute,"fixed snapshot feasibility mismatch");
                if(r.starts[i].minimumReducedCost)close(*r.starts[i].minimumReducedCost,*reference->at(i).minimumReducedCost);}
            else reference=r.starts;
        }
    std::cout<<"SNAPSHOT_AUDIT verified=true complete_reference="<<bool(reference)<<'\n';return 0;
}
#endif
// Observational harness compiled against either production version. No oracle supplies columns.
int performance(int argc,char** argv){
    const bool bidirectionalProfile=argc>1&&std::string(argv[1])=="performance-bidirectional";
    const bool cutProfile=bidirectionalProfile||(argc>1&&std::string(argv[1])=="performance-cuts");
    const bool ngProfile=argc>1&&std::string(argv[1])=="performance-ng";
    const bool layered=ngProfile||(argc>1&&std::string(argv[1])=="performance-layered");
    const bool scale=cutProfile||(argc>1&&(std::string(argv[1])=="performance-scale"||layered));
    check((bidirectionalProfile&&argc==12)||(!bidirectionalProfile&&cutProfile&&(argc==8||argc==9||argc==11))||(!cutProfile&&((!layered&&(argc==6||(scale&&argc==7)))||(layered&&argc==7)||(ngProfile&&argc==11))),"performance-bidirectional file seconds strategy plain|bucket cuts scope max-labels forward|bidirectional sharing-on|off fraction; legacy performance modes unchanged");
    const auto s=performanceStage(argv[2]);
    auto strategy=BranchStrategy::None;const std::string mode=argv[4];
    if(mode=="rf")strategy=BranchStrategy::RyanFoster;else if(mode=="arc")strategy=BranchStrategy::StartDirectedArc;
#ifndef DVRP_FROZEN_BASELINE
    else if(mode=="arc-undirected")strategy=BranchStrategy::StartUndirectedEdge;
    else if(mode=="arc-aggregate")strategy=BranchStrategy::AggregatedDirectedArc;
    else if(mode=="arc-undirected-aggregate")strategy=BranchStrategy::AggregatedUndirectedEdge;
#endif
    check(strategy!=BranchStrategy::None,"unknown performance branching strategy");
    const auto backend=std::string(argv[5])=="plain"?PricingBackend::PlainLabeling:PricingBackend::BucketGraph;
    BpOptions options(strategy,backend);options.timeLimitSeconds=std::stod(argv[3]);
#ifndef DVRP_FROZEN_BASELINE
    if(bidirectionalProfile) {
        const std::string direction=argv[9],share=argv[10];
        check(direction=="forward"||direction=="bidirectional","invalid pricing direction");check(share=="on"||share=="off","invalid sharing setting");
        options.nodeCg.pricing.direction=direction=="bidirectional"?PricingDirection::Bidirectional:PricingDirection::Forward;
        options.nodeCg.pricing.shareBackwardLabels=share=="on";options.nodeCg.pricing.meetingFraction=std::stod(argv[11]);
    }
    if(cutProfile){const std::string cut=argv[6],scope=argv[7];
        check(cut=="off"||cut=="rcc"||cut=="lm"||cut=="both","unknown cut mode");check(scope=="root"||scope=="tree","unknown cut scope");
        options.nodeCg.cuts.mode=cut=="off"?CutMode::Off:cut=="rcc"?CutMode::Rcc:cut=="lm"?CutMode::LmSrc:CutMode::Both;
        options.nodeCg.cuts.scope=scope=="root"?CutScope::RootOnly:CutScope::EveryNode;options.nodeCg.ng.enabled=true;
        if(argc>=9){ // Test-only budget override; old invocations keep the production default.
            const std::string value=argv[8];std::size_t consumed=0;
            check(!value.empty()&&value.find_first_not_of("0123456789")==std::string::npos,"invalid cut-profile label limit");
            const auto limit=std::stoull(value,&consumed);
            check(consumed==value.size()&&limit>0&&limit<=4000000,"cut-profile label limit must be between 1 and 4000000");
            options.nodeCg.pricing.maxLabels=static_cast<std::size_t>(limit);
        }
        if(argc==11){const std::string size=argv[9],memory=argv[10];
            check(size=="3"||size=="4"||size=="5","Rank-1 max base must be 3/4/5");
            check(memory=="on"||memory=="off","memory selection on/off required");
            options.nodeCg.cuts.lm.maxBaseSize=std::stoi(size);options.nodeCg.cuts.lm.optimizeMemory=memory=="on";
        }
    }
    if(ngProfile){const std::string mode=argv[6];check(mode=="ng"||mode=="full","ng/full required");
        options.nodeCg.ng.enabled=true;options.nodeCg.ng.initialSize=mode=="full"?std::max(std::size_t(1),s.customers.size()):8;
        if(argc==11){ // Experiment-only overrides; production defaults and CLI are unchanged.
            options.nodeCg.ng.initialSize=std::stoull(argv[7]);
            options.nodeCg.ng.maxAugmentationRounds=std::stoull(argv[8]);
            check(std::string(argv[9])=="on"||std::string(argv[9])=="off","on/off required");
            options.nodeCg.useHeuristicPricing=std::string(argv[9])=="on";
            options.nodeCg.ng.augmentationTimeFraction=std::stod(argv[10]);
        }}
    else if(layered){check(std::string(argv[6])=="on"||std::string(argv[6])=="off","on/off required");options.nodeCg.useHeuristicPricing=std::string(argv[6])=="on";}
#endif
    if(scale) {
        // Scale experiments explicitly align nested time limits; production defaults
        // and the previous performance protocol remain unchanged.
        options.nodeCg.timeLimitSeconds=options.timeLimitSeconds;
        options.nodeCg.pricing.timeLimitSeconds=options.timeLimitSeconds;
        options.nodeCg.rmp.timeLimitSeconds=options.timeLimitSeconds;
        if(argc==7&&!layered) {
            std::size_t consumed=0;
            const auto limit=std::stoull(argv[6],&consumed);
            check(consumed==std::string(argv[6]).size()&&limit>0&&limit<=1000000,
                  "scale label limit must be between 1 and 1000000");
            options.nodeCg.pricing.maxLabels=static_cast<std::size_t>(limit);
        }
    }
    const auto r=DVRP_BpController{}.solve(s,options);const auto& p=r.pricingStatistics;
    std::size_t iterations=0,added=0,phaseOneIterations=0;double lpSeconds=0,phaseOneSeconds=0;
#ifndef DVRP_FROZEN_BASELINE
    std::size_t ngMemory=0,ngRepeated=0,branchRows=0;
    for(const auto& node:r.nodes)for(const auto& it:node.iterations){ngMemory=std::max(ngMemory,it.ngMaxNeighborhood);ngRepeated=std::max(ngRepeated,it.ngPositiveRepeatedColumns);branchRows=std::max(branchRows,it.ngBranchRows);}
#endif
    for(const auto& node:r.nodes)for(const auto& it:node.iterations){++iterations;added+=it.addedColumns;lpSeconds+=it.lpSeconds;
        if(it.phase==RmpPhase::Feasibility){++phaseOneIterations;phaseOneSeconds+=it.lpSeconds+it.pricingSeconds;}}
    auto number=[](std::optional<double> x){std::ostringstream out;out<<std::setprecision(16);if(x)out<<*x;else out<<"null";return out.str();};
    std::cout<<std::setprecision(16)<<"STAGE time=0 external_starts="<<s.externalStarts.size()<<'\n'
        <<"SOLVE status="<<bpStatusName(r.status)<<" lb="<<number(r.lowerBound)<<" ub="<<number(r.upperBound)
        <<" abs_gap="<<number(r.absoluteGap)<<" nodes_solved="<<r.nodesSolved<<" nodes_split="<<r.nodesSplit
        <<" remaining_nodes="<<r.remainingNodes<<" pricing_calls="<<r.pricingCalls<<" labels="<<p.generatedLabels
        <<" max_labels="<<options.nodeCg.pricing.maxLabels
        <<" dominance_checks="<<p.dominanceChecks<<" graph_seconds="<<p.graphBuildSeconds<<" search_seconds="<<p.searchSeconds
        <<" lp_seconds="<<lpSeconds<<" cg_iterations="<<iterations<<" added_columns="<<added
        <<" phase1_iterations="<<phaseOneIterations<<" phase1_lp_pricing_seconds="<<phaseOneSeconds;
#ifndef DVRP_FROZEN_BASELINE
    std::cout<<" ng_max_memory="<<ngMemory<<" ng_positive_repeated_peak="<<ngRepeated<<" ng_branch_rows_peak="<<branchRows;
    std::cout<<" ng_augmentations="<<r.ngAugmentations<<" ng_mandatory="<<r.ngMandatoryAugmentations
             <<" ng_full_fallbacks="<<r.ngFullFallbacks<<" ng_filtered_columns="<<r.ngFilteredColumns;
    std::cout<<" graph_builds="<<p.graphBuilds<<" cache_hits="<<p.graphCacheHits<<" inherited_columns="<<r.inheritedColumns;
    // Keep SOLVE fields numeric for the established Python benchmark parsers.
    std::cout<<" pricing_direction="<<int(r.direction==PricingDirection::Bidirectional)
        <<" forward_labels="<<p.forwardLabels<<" backward_labels="<<p.backwardLabels
        <<" backward_groups="<<p.backwardGroups<<" backward_reuse_starts="<<p.backwardReuseStarts
        <<" join_checks="<<p.joinChecks<<" feasible_joins="<<p.feasibleJoins
        <<" forward_seconds="<<p.forwardSeconds<<" backward_seconds="<<p.backwardSeconds<<" join_seconds="<<p.joinSeconds;
    std::cout<<" light_calls="<<r.lightPricingCalls<<" heavy_calls="<<r.heavyPricingCalls<<" exact_calls="<<r.exactPricingCalls
             <<" light_seconds="<<r.lightPricingSeconds<<" heavy_seconds="<<r.heavyPricingSeconds<<" exact_seconds="<<r.exactPricingSeconds;
    double optimizeSeconds=0,readSeconds=0,verifySeconds=0,registrationSeconds=0,snapshotSeconds=0;
    std::size_t registered=0,copied=0,verified=0,preparedPeak=0,rowEntryPeak=0;
    for(const auto& node:r.nodes)for(const auto& it:node.iterations) {
        optimizeSeconds+=it.rmpData.optimizeSeconds;readSeconds+=it.rmpData.readSeconds;
        verifySeconds+=it.rmpData.verificationSeconds;registrationSeconds+=it.registrationSeconds;snapshotSeconds+=it.snapshotSeconds;
        registered+=it.registeredColumns;copied+=it.copiedSnapshotColumns;verified+=it.rmpData.verifiedColumns;
        preparedPeak=std::max(preparedPeak,it.rmpData.preparedColumns);rowEntryPeak=std::max(rowEntryPeak,it.rmpData.preparedRowEntries);
    }
    std::cout<<" optimize_seconds="<<optimizeSeconds<<" read_seconds="<<readSeconds<<" verify_seconds="<<verifySeconds
        <<" registration_seconds="<<registrationSeconds<<" snapshot_seconds="<<snapshotSeconds
        <<" registered_columns="<<registered<<" snapshot_copied_columns="<<copied<<" verified_columns="<<verified
        <<" prepared_columns_peak="<<preparedPeak<<" prepared_row_entries_peak="<<rowEntryPeak;
    std::cout<<" cut_calls="<<r.cutStatistics.calls<<" cut_rounds="<<r.cutStatistics.rounds<<" cut_work="<<r.cutStatistics.work
        <<" cut_rcc="<<r.cutStatistics.newRcc<<" cut_lm="<<r.cutStatistics.newLm<<" cut_updates="<<r.cutStatistics.memoryUpdates
        <<" cut_inherited="<<r.cutStatistics.inherited<<" cut_active_peak="<<r.cutStatistics.active<<" cut_memory_peak="<<r.cutStatistics.maxMemory
        <<" cut_seconds="<<r.cutStatistics.seconds;
    std::optional<double> rootLp;if(!r.nodes.empty())rootLp=r.nodes.front().lpObjective;
    std::cout<<" root_lp="<<number(rootLp);
    std::size_t high=0,weighted=0,memoryNodes=0;
    if(!r.nodes.empty() && r.nodes.front().cuts)for(const auto& c:r.nodes.front().cuts->definitions)
        if(c.family==RouteOpt::Cuts::CutFamily::LmSrc){high+=c.customers.size()>3;
            weighted+=c.denominator!=2 || (!c.multipliers.empty() && *std::max_element(c.multipliers.begin(),c.multipliers.end())>1);
            memoryNodes+=c.memory.size();}
    std::cout<<" rank1_max_base="<<options.nodeCg.cuts.lm.maxBaseSize<<" rank1_memory_selection="<<options.nodeCg.cuts.lm.optimizeMemory
        <<" cut_high_root="<<high<<" cut_weighted_root="<<weighted<<" cut_memory_total_root="<<memoryNodes;
    std::size_t planning=0,discovery=0,commit=0,commits=0;
    for(const auto& node:r.nodes)for(const auto& rec:node.cutRounds){
        check(rec.work==rec.planningWork+rec.discoveryWork+rec.commitWork,"cut work ledger mismatch");
        planning+=rec.planningWork;discovery+=rec.discoveryWork;commit+=rec.commitWork;
        if(rec.family==RouteOpt::Cuts::CutFamily::LmSrc && rec.updates){
            check(rec.commitWork<=rec.commitReserve,"commit exceeds structural reserve");++commits;}}
    std::cout<<" rank1_balanced_selection="<<options.nodeCg.cuts.lm.balancedSelection
        <<" cut_planning_work="<<planning<<" cut_discovery_work="<<discovery
        <<" cut_commit_work="<<commit<<" lm_reserved_commits="<<commits;
#else
    // Old API does not expose graph invocation count; don't invent measurements.
    std::cout<<" graph_builds=null cache_hits=0 inherited_columns=0";
#endif
    std::cout<<" seconds="<<r.seconds<<" message="<<std::quoted(r.message)<<'\n';
    for(const auto& node:r.nodes)if(node.candidate&&std::holds_alternative<ArcDecision>(node.candidate->decision)){
        const auto& a=std::get<ArcDecision>(node.candidate->decision).arc;
        std::cout<<"BRANCH start="<<a.startKey<<" from_kind="<<int(a.from.kind)<<" from="<<a.from.customerId
                 <<" to_kind="<<int(a.to.kind)<<" to="<<a.to.customerId<<" flow="<<node.candidate->flow<<'\n';}
    if(r.incumbent)for(const auto& route:r.incumbent->routes){std::cout<<"ROUTE start="<<route.startKey<<" customers=[";
        for(std::size_t i=0;i<route.customerSequence.size();++i)std::cout<<(i?",":"")<<route.customerSequence[i];std::cout<<"]\n";}
    std::cout<<"SUMMARY solve_calls=1 complete="<<(r.status==BpStatus::Optimal?"true":"false")<<'\n';
    return r.status==BpStatus::Optimal?0:4;
}
}
int main(int argc,char** argv){try{
#ifndef DVRP_FROZEN_BASELINE
if(argc>1&&std::string(argv[1])=="snapshot-bidirectional")return snapshotPerformance(argc,argv);
#endif
if(argc>1&&(std::string(argv[1])=="performance"||std::string(argv[1])=="performance-scale"||std::string(argv[1])=="performance-layered"||std::string(argv[1])=="performance-ng"||std::string(argv[1])=="performance-cuts"||std::string(argv[1])=="performance-bidirectional"))return performance(argc,argv);check(argc==2,"case required");std::string name=argv[1];
    if(name=="random")randomCases();else if(name=="fixtures")fixtures();else throw std::runtime_error("unknown case");
    std::cout<<"verified BP solves="<<solves<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
