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
    check((bidirectionalProfile&&(argc==12||argc==14||argc==16||argc==17||argc==18||argc==19||argc==20||argc==22||argc==23||argc==24))||(!bidirectionalProfile&&cutProfile&&(argc==8||argc==9||argc==11))||(!cutProfile&&((!layered&&(argc==6||(scale&&argc==7)))||(layered&&argc==7)||(ngProfile&&argc==11))),"performance-bidirectional file seconds strategy plain|bucket cuts scope max-labels forward|bidirectional sharing-on|off fraction [management-on|off lm-quota-16|32 [early-on|off productive-soft-limit-rounds [batch-on|off [stabon|staboff [poolon|pooloff [safeon|safeoff [node|arc shrinkon|shrinkoff [branch-off|branch-history|branch-fixed|branch-bkf [lp-off|lp-basis|lp-full]]]]]]]]]; legacy performance modes unchanged");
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
        if(argc>=14) {
            const std::string management=argv[12],quota=argv[13];
            check(management=="on"||management=="off","management on/off required");
            check(quota=="16"||quota=="32","test quota must be 16/32");
            options.nodeCg.cuts.management.enabled=management=="on";
            options.nodeCg.cuts.lm.maxActiveCuts=std::stoull(quota);
        }
        if(argc>=16) {
            const std::string early=argv[14],rounds=argv[15];
            check(early=="on"||early=="off","early supply on/off required");
            check(!rounds.empty()&&rounds.find_first_not_of("0123456789")==std::string::npos,"invalid productive soft-limit round limit");
            options.nodeCg.earlySupply.enabled=early=="on";
            options.nodeCg.earlySupply.maxProductiveSoftLimitRoundsPerLevel=std::stoull(rounds);
            if(argc>=17) {
                const std::string batch=argv[16];check(batch=="on"||batch=="off","early batch on/off required");
                options.nodeCg.earlySupply.stopAfterBatch=batch=="on";
            }
            if(argc>=18) {
                const std::string stabilization=argv[17];
                check(stabilization=="stabon"||stabilization=="staboff","stabon/staboff required");
                options.nodeCg.stabilization.enabled=stabilization=="stabon";
            }
            if(argc>=19){const std::string pool=argv[18];check(pool=="poolon"||pool=="pooloff","poolon/pooloff required");options.nodeCg.poolMip.enabled=pool=="poolon";}
            if(argc>=20){const std::string safe=argv[19];check(safe=="safeon"||safe=="safeoff","safeon/safeoff required");options.nodeCg.pricing.safeArcs.enabled=safe=="safeon";}
            if(argc>=22) {
                const std::string mode=argv[20],shrink=argv[21];
                check(mode=="node"||mode=="arc","node/arc memory required");
                check(shrink=="shrinkon"||shrink=="shrinkoff","shrinkon/shrinkoff required");
                options.nodeCg.cuts.lm.memoryMode=mode=="arc"?RouteOpt::Cuts::LmMemoryMode::Arc:RouteOpt::Cuts::LmMemoryMode::Node;
                options.nodeCg.cuts.lm.shrinkMemory=shrink=="shrinkon";
            }
            if(argc>=23) {
                const std::string branch=argv[22];
                check(branch=="branch-off"||branch=="branch-history"||branch=="branch-fixed"||branch=="branch-bkf","invalid branch-testing profile");
                options.branchTesting.enabled=branch!="branch-off";
                options.branchTesting.useHistory=true;
                options.branchTesting.useBkf=branch=="branch-bkf";
                if(branch=="branch-history") {
                    options.branchTesting.nodeSeconds=0;
                    options.branchTesting.stageSeconds=0;
                }
            }
            if(argc==24) {
                const std::string reuse=argv[23];
                check(reuse=="lp-off"||reuse=="lp-basis"||reuse=="lp-full","invalid LP-reuse profile");
                options.nodeCg.lpReuse.enabled=reuse!="lp-off";
                if(reuse=="lp-basis") {
                    options.nodeCg.lpReuse.cloneParentModel=false;
                    options.nodeCg.lpReuse.cleanColumns=false;
                    options.nodeCg.lpReuse.dualSimplex=true;
                    options.nodeCg.lpReuse.inheritBasis=true;
                }
            }
        }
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
#ifndef DVRP_FROZEN_BASELINE
    // Test-only observability, before the solver clock starts. If the external
    // watchdog terminates the process, this profile is NOT a completed result.
    std::cout<<std::setprecision(16)<<"PROFILE customers="<<s.customers.size()<<" external_starts="<<s.externalStarts.size()
        <<" strategy="<<int(options.strategy)<<" backend="<<int(options.nodeCg.pricing.backend)
        <<" pricing_direction="<<int(options.nodeCg.pricing.direction)<<" meeting_fraction="<<options.nodeCg.pricing.meetingFraction
        <<" backward_sharing="<<options.nodeCg.pricing.shareBackwardLabels<<" bidirectional_balance="<<options.nodeCg.pricing.balanceBidirectional
        <<" internal_seconds="<<options.timeLimitSeconds<<" ng="<<options.nodeCg.ng.enabled<<" ng_initial_size="<<options.nodeCg.ng.initialSize
        <<" layered="<<options.nodeCg.useHeuristicPricing<<" batch_size="<<options.nodeCg.pricing.maxNegativeRoutesPerStart
        <<" inherit_routes="<<options.inheritParentRoutes<<" bucket_cache="<<options.nodeCg.pricing.cacheBucketGraph
        <<" bucket_count="<<options.nodeCg.pricing.bucketCount<<" max_labels="<<options.nodeCg.pricing.maxLabels
        <<" max_catalog_routes="<<options.maxCatalogRoutes<<" max_nodes="<<options.maxNodes<<" max_cg_iterations="<<options.nodeCg.maxIterations
        <<" cuts="<<int(options.nodeCg.cuts.mode)<<" cut_scope="<<int(options.nodeCg.cuts.scope)
        <<" cut_management="<<options.nodeCg.cuts.management.enabled<<" cut_lm_quota="<<options.nodeCg.cuts.lm.maxActiveCuts
        <<" rank1_max_base="<<options.nodeCg.cuts.lm.maxBaseSize<<" rank1_memory_selection="<<options.nodeCg.cuts.lm.optimizeMemory
        <<" rank1_balanced_selection="<<options.nodeCg.cuts.lm.balancedSelection
        <<" cut_arc_memory_mode="<<(options.nodeCg.cuts.lm.memoryMode==RouteOpt::Cuts::LmMemoryMode::Arc)
        <<" cut_memory_shrink="<<options.nodeCg.cuts.lm.shrinkMemory
        <<" early_supply="<<options.nodeCg.earlySupply.enabled<<" soft_retry_limit="<<options.nodeCg.earlySupply.maxProductiveSoftLimitRoundsPerLevel
        <<" early_batch="<<options.nodeCg.earlySupply.stopAfterBatch<<" stabilization="<<options.nodeCg.stabilization.enabled
        <<" pool_mip="<<options.nodeCg.poolMip.enabled<<" safe_arc_enabled="<<options.nodeCg.pricing.safeArcs.enabled
        <<" branch_enabled="<<options.branchTesting.enabled<<" lp_reuse_enabled="<<options.nodeCg.lpReuse.enabled<<'\n'<<std::flush;
#endif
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
    std::cout<<" first_incumbent_seconds="<<number(r.firstIncumbentSeconds)
             <<" cg_integer_improvements="<<r.cgIntegerImprovements<<" integer_check_seconds="<<r.integerCheckSeconds;
    std::cout<<" ng_max_memory="<<ngMemory<<" ng_positive_repeated_peak="<<ngRepeated<<" ng_branch_rows_peak="<<branchRows;
    std::cout<<" ng_augmentations="<<r.ngAugmentations<<" ng_mandatory="<<r.ngMandatoryAugmentations
             <<" ng_full_fallbacks="<<r.ngFullFallbacks<<" ng_filtered_columns="<<r.ngFilteredColumns;
    std::cout<<" graph_builds="<<p.graphBuilds<<" cache_hits="<<p.graphCacheHits<<" inherited_columns="<<r.inheritedColumns;
    std::cout<<" safe_arc_enabled="<<options.nodeCg.pricing.safeArcs.enabled
             <<" safe_arc_builds="<<p.safeArcBuilds<<" safe_arc_work="<<p.safeArcWork
             <<" safe_arcs_removed="<<p.safeArcsRemoved<<" safe_arc_jumps="<<p.safeArcJumps
             <<" safe_arc_fallbacks="<<p.safeArcFallbacks<<" safe_arc_certificates="<<p.safeArcCertificates
             <<" safe_arc_soft_stops="<<p.safeArcSoftStops<<" safe_arc_seconds="<<p.safeArcSeconds;
    // Keep SOLVE fields numeric for the established Python benchmark parsers.
    std::cout<<" pricing_direction="<<int(r.direction==PricingDirection::Bidirectional)
        <<" forward_labels="<<p.forwardLabels<<" backward_labels="<<p.backwardLabels
        <<" backward_groups="<<p.backwardGroups<<" backward_reuse_starts="<<p.backwardReuseStarts
        <<" join_checks="<<p.joinChecks<<" feasible_joins="<<p.feasibleJoins
        <<" forward_seconds="<<p.forwardSeconds<<" backward_seconds="<<p.backwardSeconds<<" join_seconds="<<p.joinSeconds;
    std::cout<<" light_calls="<<r.lightPricingCalls<<" heavy_calls="<<r.heavyPricingCalls<<" exact_calls="<<r.exactPricingCalls
             <<" light_seconds="<<r.lightPricingSeconds<<" heavy_seconds="<<r.heavyPricingSeconds<<" exact_seconds="<<r.exactPricingSeconds;
    std::cout<<" early_supply="<<options.nodeCg.earlySupply.enabled
             <<" soft_retry_limit="<<options.nodeCg.earlySupply.maxProductiveSoftLimitRoundsPerLevel
             <<" early_batch="<<options.nodeCg.earlySupply.stopAfterBatch
             <<" light_columns="<<r.lightColumns<<" heavy_columns="<<r.heavyColumns
             <<" heuristic_batch_stops="<<p.heuristicBatchStops<<" heuristic_escalations="<<r.heuristicEscalations
             <<" heuristic_soft_limit_calls="<<r.heuristicProductiveSoftLimitCalls
             <<" first_exact_seconds="<<number(r.firstExactSeconds);
    std::cout<<" stabilization="<<options.nodeCg.stabilization.enabled
             <<" stabilization_weight="<<options.nodeCg.stabilization.centerWeight
             <<" stabilization_max_rounds="<<options.nodeCg.stabilization.maxConsecutiveRounds
             <<" stabilized_calls="<<r.stabilizedPricingCalls
             <<" stabilized_columns="<<r.stabilizedColumns
             <<" stabilization_raw_retries="<<r.stabilizationRawRetries
             <<" stabilization_rejected="<<r.stabilizationRejectedCandidates
             <<" stabilization_seconds="<<r.stabilizationSeconds;
    std::cout<<" pool_mip="<<options.nodeCg.poolMip.enabled
             <<" pool_mip_calls="<<r.poolMipCalls<<" pool_mip_witnesses="<<r.poolMipWitnesses
             <<" pool_mip_improvements="<<r.poolMipImprovements<<" pool_mip_seconds="<<r.poolMipSeconds
             <<" pool_mip_solver_seconds="<<r.poolMipMipSeconds<<" first_pool_mip_seconds="<<number(r.firstPoolMipSeconds)
             <<" pool_mip_call_seconds="<<options.nodeCg.poolMip.timeLimitSeconds
             <<" pool_mip_stage_seconds="<<options.nodeCg.poolMip.maxSecondsPerStage
             <<" pool_mip_stage_calls="<<options.nodeCg.poolMip.maxCallsPerStage
             <<" pool_mip_node_calls="<<options.nodeCg.poolMip.maxCallsPerNode;
    std::array<std::size_t,3> probeSamples{},probeComplete{},probeKSum{},probeKAdapted{};
    std::array<double,3> probeSeconds{};
    std::size_t probeCg=0,probePricing=0,probeLabels=0;
    SolverResourceStatistics probeResources;
    for(const auto& report:r.branchProbes) {
        probeCg+=report.cgIterations;probePricing+=report.pricingCalls;probeLabels+=report.generatedLabels;
        probeResources.environmentsCreated+=report.resources.environmentsCreated;
        probeResources.environmentsDestroyed+=report.resources.environmentsDestroyed;
        probeResources.modelsCreated+=report.resources.modelsCreated;
        probeResources.modelsDestroyed+=report.resources.modelsDestroyed;
        for(std::size_t level=0;level<3;++level) {
            probeKSum[level]+=report.choices[level].count;
            probeKAdapted[level]+=report.choices[level].adapted;
        }
        for(const auto& sample:report.samples) {
            const auto level=static_cast<std::size_t>(sample.level);
            check(level<3,"invalid reported probe level");
            ++probeSamples[level];probeComplete[level]+=sample.completed;probeSeconds[level]+=sample.seconds;
        }
    }
    std::cout<<" branch_enabled="<<options.branchTesting.enabled<<" branch_history="<<options.branchTesting.useHistory
        <<" branch_bkf="<<options.branchTesting.useBkf<<" branch_probes="<<r.branchProbes.size()
        <<" branch_seconds="<<r.branchTestingSeconds<<" branch_node_budget="<<options.branchTesting.nodeSeconds
        <<" branch_stage_budget="<<options.branchTesting.stageSeconds
        <<" branch_history_hits="<<r.branchTesting.historyHits<<" branch_history_samples="<<r.branchTesting.samples
        <<" branch_bkf_calls="<<r.branchTesting.bkfCalls<<" branch_bkf_adaptations="<<r.branchTesting.bkfAdaptations
        <<" branch_node_observations="<<r.branchTesting.nodeObservations<<" branch_r_best="<<r.branchTesting.rBest<<" branch_f="<<r.branchTesting.f
        <<" branch_trial_cg="<<probeCg<<" branch_trial_pricing="<<probePricing<<" branch_trial_labels="<<probeLabels
        <<" branch_env_created="<<probeResources.environmentsCreated<<" branch_env_destroyed="<<probeResources.environmentsDestroyed
        <<" branch_models_created="<<probeResources.modelsCreated<<" branch_models_destroyed="<<probeResources.modelsDestroyed;
    const std::array<const char*,3> levelNames{"lp","heuristic","exact"};
    for(std::size_t level=0;level<3;++level) {
        const std::string prefix=std::string(" branch_")+levelNames[level];
        std::cout<<prefix<<"_samples="<<probeSamples[level]<<prefix<<"_complete="<<probeComplete[level]
            <<prefix<<"_seconds="<<probeSeconds[level]<<prefix<<"_k_sum="<<probeKSum[level]
            <<prefix<<"_k_adapted="<<probeKAdapted[level]<<prefix<<"_last_k="<<r.branchTesting.lastK[level]
            <<prefix<<"_pairs="<<r.branchTesting.testingPairs[level]<<prefix<<"_testing_seconds="<<r.branchTesting.testingSeconds[level];
    }
    std::cout<<" lp_reuse_enabled="<<options.nodeCg.lpReuse.enabled
        <<" lp_reuse_clone="<<options.nodeCg.lpReuse.cloneParentModel
        <<" lp_reuse_basis="<<options.nodeCg.lpReuse.inheritBasis
        <<" lp_reuse_cleanup="<<options.nodeCg.lpReuse.cleanColumns
        <<" lp_reuse_dual_simplex="<<options.nodeCg.lpReuse.dualSimplex
        <<" lp_cold_builds="<<r.lpReuse.coldBuilds<<" lp_clone_attempts="<<r.lpReuse.cloneAttempts
        <<" lp_cloned_models="<<r.lpReuse.clonedModels<<" lp_clone_fallbacks="<<r.lpReuse.cloneFallbacks
        <<" lp_basis_attempts="<<r.lpReuse.basisAttempts<<" lp_basis_restored="<<r.lpReuse.basisRestored
        <<" lp_basis_rejected="<<r.lpReuse.basisRejected<<" lp_cleanup_calls="<<r.lpReuse.cleanupCalls
        <<" lp_removed_columns="<<r.lpReuse.removedColumns<<" lp_models_cached="<<r.lpReuse.modelsCached
        <<" lp_model_seconds="<<r.lpReuse.modelSeconds<<" lp_basis_seconds="<<r.lpReuse.basisSeconds
        <<" lp_cleanup_seconds="<<r.lpReuse.cleanupSeconds<<" lp_add_columns_seconds="<<r.lpReuse.addColumnsSeconds
        <<" lp_simplex_iterations="<<r.simplexIterations;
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
        <<" cut_arc_memory_mode="<<(options.nodeCg.cuts.lm.memoryMode==RouteOpt::Cuts::LmMemoryMode::Arc)
        <<" cut_memory_shrink="<<options.nodeCg.cuts.lm.shrinkMemory
        <<" cut_arc_memory_peak="<<r.cutStatistics.maxArcMemory
        <<" cut_memory_reduction_attempts="<<r.cutStatistics.memoryReductionAttempts
        <<" cut_memory_reductions="<<r.cutStatistics.memoryReductions
        <<" cut_memory_entries_removed="<<r.cutStatistics.memoryEntriesRemoved
        <<" cut_memory_reduction_work="<<r.cutStatistics.memoryReductionWork
        <<" cut_memory_reduction_seconds="<<r.cutStatistics.memoryReductionSeconds
        <<" cut_rcc="<<r.cutStatistics.newRcc<<" cut_lm="<<r.cutStatistics.newLm<<" cut_updates="<<r.cutStatistics.memoryUpdates
        <<" cut_inherited="<<r.cutStatistics.inherited<<" cut_active_peak="<<r.cutStatistics.active<<" cut_memory_peak="<<r.cutStatistics.maxMemory
        <<" cut_seconds="<<r.cutStatistics.seconds
        <<" cut_management="<<options.nodeCg.cuts.management.enabled<<" cut_lm_quota="<<options.nodeCg.cuts.lm.maxActiveCuts
        <<" cut_observations="<<r.cutStatistics.managementObservations<<" cut_management_work="<<r.cutStatistics.managementWork
        <<" cut_quota_hits="<<r.cutStatistics.managementQuotaHits<<" cut_retirement_candidates="<<r.cutStatistics.managementCandidates
        <<" cut_retirement_passes="<<r.cutStatistics.retirementPasses<<" cut_retired_rcc="<<r.cutStatistics.retiredRcc
        <<" cut_retired_lm="<<r.cutStatistics.retiredLm<<" cut_management_seconds="<<r.cutStatistics.managementSeconds;
    std::optional<double> rootLp;if(!r.nodes.empty())rootLp=r.nodes.front().lpObjective;
    std::optional<double> rootSeconds;
    double rootLpPricingSeconds=0;
    if(!r.nodes.empty()) {
        // Recorded node wall time, including node handling, not pure CG time.
        // The sum below is only measured LP + pricing calls and excludes overhead.
        rootSeconds=r.nodes.front().seconds;
        for(const auto& it:r.nodes.front().iterations)rootLpPricingSeconds+=it.lpSeconds+it.pricingSeconds;
    }
    std::cout<<" root_lp="<<number(rootLp)<<" root_seconds="<<number(rootSeconds)
        <<" root_lp_pricing_seconds="<<rootLpPricingSeconds<<" catalog_routes="<<r.catalogRoutes
        <<" preparation_seconds="<<r.preparationSeconds<<" peak_retained_labels="<<p.peakRetainedLabels
        <<" bound_skips="<<p.boundSkips<<" extended_labels="<<p.extendedLabels
        <<" cut_soft_stops="<<r.cutStatistics.softStops<<" cut_skipped="<<r.cutStatistics.skipped;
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
#ifndef DVRP_FROZEN_BASELINE
    // Retrospective traces are emitted AFTER solve(), never inside pricing/LP.
    // Thus r.seconds excludes trace I/O. Flush the result/witness first; a hard
    // external stop can leave an incomplete trace, which must not be fabricated.
    std::cout<<std::flush;
    constexpr std::size_t traceLimit=20000;
    std::size_t traceIterations=0,availableIterations=0;
    for(const auto& node:r.nodes) {
        double nodeLpSeconds=0,nodePricingSeconds=0;
        for(const auto& it:node.iterations){nodeLpSeconds+=it.lpSeconds;nodePricingSeconds+=it.pricingSeconds;}
        availableIterations+=node.iterations.size();
        std::cout<<"DIAG_NODE node="<<node.context.nodeId<<" parent=";
        if(node.parentId)std::cout<<*node.parentId;else std::cout<<"null";
        std::cout<<" depth="<<node.depth<<" seconds="<<node.seconds<<" cg_status=";
        if(node.cgStatus)std::cout<<int(*node.cgStatus);else std::cout<<"null";
        std::cout<<" inherited_lb="<<node.inheritedLowerBound<<" node_lb="<<number(node.nodeLowerBound)
            <<" lp="<<number(node.lpObjective)<<" incumbent="<<number(node.incumbentCost)
            <<" iterations="<<node.iterations.size()<<" lp_seconds="<<nodeLpSeconds<<" pricing_seconds="<<nodePricingSeconds
            <<" cut_seconds="<<node.cutStatistics.seconds<<" new_rcc="<<node.cutStatistics.newRcc
            <<" new_lm="<<node.cutStatistics.newLm<<" cut_soft_stops="<<node.cutStatistics.softStops
            <<" cut_stop_reason="<<int(node.cutStatistics.stopReason)<<" root_cut_schedule="<<node.cutStatistics.rootScheduleUsed
            <<" action="<<std::quoted(node.action)<<'\n';
        for(std::size_t round=0;round<node.cutRounds.size();++round) {
            const auto& cut=node.cutRounds[round];
            std::cout<<"DIAG_CUT node="<<node.context.nodeId<<" attempt="<<round+1
                <<" family="<<int(cut.family)<<" status="<<int(cut.status)
                <<" old_revision="<<cut.oldRevision<<" new_revision="<<cut.newRevision
                <<" bound_before="<<number(cut.boundBefore)<<" bound_after="<<number(cut.boundAfter)
                <<" repricing_seconds="<<number(cut.repricingSeconds)<<" separation_seconds="<<cut.seconds
                <<" active_rcc="<<cut.activeRccBefore<<" active_lm="<<cut.activeLmBefore
                <<" candidates="<<cut.candidateCount<<" committed="<<cut.updates
                <<" generated="<<cut.discovery.generated<<" full_violated="<<cut.discovery.fullViolated
                <<" memory_rejected="<<cut.discovery.memoryRejected<<" memory_unchanged="<<cut.discovery.unchangedMemory
                <<" active_quota_rejected="<<cut.discovery.activeQuotaRejected<<" state_quota_rejected="<<cut.discovery.stateQuotaRejected
                <<" work="<<cut.work<<" planning_work="<<cut.planningWork<<" discovery_work="<<cut.discoveryWork
                <<" discovery_limit="<<cut.discoveryLimit<<" commit_reserve="<<cut.commitReserve<<" commit_work="<<cut.commitWork
                <<" max_rounds="<<cut.effectiveMaxRounds<<" max_work="<<cut.effectiveMaxWork<<" max_updates="<<cut.effectiveMaxUpdates
                <<" max_active_rcc="<<cut.effectiveMaxActiveRcc<<" max_active_lm="<<cut.effectiveMaxActiveLm
                <<" max_states_per_customer="<<cut.effectiveStatesPerCustomer<<" message="<<std::quoted(cut.message)<<'\n';
        }
        for(const auto& it:node.iterations) {
            if(traceIterations==traceLimit)break;
            ++traceIterations;
            std::cout<<"DIAG_ITER node="<<node.context.nodeId<<" iteration="<<it.iteration
                <<" phase="<<int(it.phase)<<" model_revision="<<it.modelRevision
                <<" elapsed_seconds="<<it.elapsedSeconds<<" lp_seconds="<<it.lpSeconds<<" pricing_seconds="<<it.pricingSeconds
                <<" lp_status="<<int(it.lpStatus)<<" pricing_status=";
            if(it.pricingStatus)std::cout<<int(*it.pricingStatus);else std::cout<<"null";
            std::cout<<" pricing_level="<<int(it.pricingLevel)<<" pricing_direction="<<int(it.pricingDirection)
                <<" lp="<<number(it.objective)<<" artificial="<<number(it.artificialSum)<<" bound=";
            if(it.bound)std::cout<<it.bound->lowerBound;else std::cout<<"null";
            std::cout<<" columns_before="<<it.columnsBefore<<" columns_after="<<it.columnsAfter<<" added="<<it.addedColumns
                <<" ng_max_memory="<<it.ngMaxNeighborhood<<" ng_repeated="<<it.ngPositiveRepeatedColumns
                <<" integer_cost="<<number(it.integerRouteCost)<<" integer_improved="<<it.integerImproved;
            if(it.pricingStatistics) {
                const auto& stats=*it.pricingStatistics;
                std::cout<<" labels="<<stats.generatedLabels<<" forward_labels="<<stats.forwardLabels
                    <<" backward_labels="<<stats.backwardLabels<<" dominance_checks="<<stats.dominanceChecks
                    <<" join_checks="<<stats.joinChecks<<" feasible_joins="<<stats.feasibleJoins
                    <<" forward_seconds="<<stats.forwardSeconds<<" backward_seconds="<<stats.backwardSeconds
                    <<" join_seconds="<<stats.joinSeconds<<" graph_seconds="<<stats.graphBuildSeconds
                    <<" bound_skips="<<stats.boundSkips;
            }
            std::cout<<" action="<<std::quoted(it.action)<<'\n';
        }
    }
    std::cout<<"DIAG_TRACE iterations_emitted="<<traceIterations<<" iterations_available="<<availableIterations
        <<" truncated="<<(traceIterations<availableIterations)<<" limit="<<traceLimit<<'\n';
#endif
    std::cout<<"SUMMARY solve_calls=1 complete="<<(r.status==BpStatus::Optimal?"true":"false")<<'\n';
    std::cout<<std::flush;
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
