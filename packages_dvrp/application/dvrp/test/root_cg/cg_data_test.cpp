// Independent coefficient/MIP checks and deterministic allocation faults for CG data handling.
#include "bp_controller.hpp"
#include "simulation_controller.hpp"
#include "../ng/ng_oracle.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
#include <span>
#include <sstream>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif
using namespace NgOracle;

#ifndef DVRP_CG_DATA_BASELINE
namespace AllocationFault { thread_local long remaining=-1; thread_local std::size_t calls=0; }
void* operator new(std::size_t size) {
    ++AllocationFault::calls;
    if(AllocationFault::remaining>=0 && AllocationFault::remaining--==0) {
        AllocationFault::remaining=-1; throw std::bad_alloc{};
    }
    if(auto p=std::malloc(size?size:1))return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete(void* p,std::size_t) noexcept {std::free(p);}
void* operator new[](std::size_t n) {return ::operator new(n);}
void operator delete[](void* p) noexcept {::operator delete(p);}
void operator delete[](void* p,std::size_t) noexcept {::operator delete(p);}
namespace RouteOpt::Application::DVRP::RootCgDetail {
    std::size_t updateSnapshot(std::optional<RootCgSnapshot>&,const RmpLpResult&,const std::vector<RmpColumn>&);
}
#endif
namespace {
constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
StageProblem fractional() {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=2;
    for(auto& c:s.customers)c.location={10,0};return s;
}
void auditSnapshot(const StageProblem& s,const RootCgSnapshot& x) {
    const auto& lp=x.lp;check(lp.lambda.size()==x.columns.size(),"old lambda with newer column pool");
    std::map<int,double> cover,starts;double cost=0;
    for(const auto& c:s.customers)cover[c.id]=0;
    for(const auto& k:s.externalStarts)starts[k.startKey]=0;
    for(std::size_t j=0;j<x.columns.size();++j){const auto& c=x.columns[j];check(c.id==j,"model-local ID moved");
        for(int id:c.route.customerSequence)cover.at(id)+=lp.lambda[j];
        if(c.route.startKey)starts.at(c.route.startKey)+=lp.lambda[j];cost+=c.cost*lp.lambda[j];}
    std::size_t h=0;
    for(const auto& c:s.customers)close(cover.at(c.id)+lp.artificial[h++],1,"coverage after snapshot update");
    for(const auto& k:s.externalStarts)close(starts.at(k.startKey)+lp.artificial[h++],1,"external start after snapshot update");
    if(lp.phase==RmpPhase::Cost)close(cost,*lp.routeCost,"snapshot cost");
    if(x.bound)check(x.bound->stamp==lp.stamp && x.bound->modelRevision==lp.modelRevision,"stale snapshot bound");
}
#ifndef DVRP_CG_DATA_BASELINE
void bidirectionalFaults() {
#if defined(_MSC_VER) && defined(_DEBUG)
    std::cout<<"Allocation injection requires Release/ASAN, not checked-iterator noexcept moves\n";
#else
    auto s=sample();auto data=std::make_shared<const StageData>(s);std::size_t failures=0,retries=0;
    for(auto backend:backends)for(bool relaxed:{false,true}) {
        auto ng=relaxed?makeNgState(data,1):nullptr;
        RmpDuals d;d.stageId=s.stageId;d.phase=RmpPhase::Cost;d.ng=ng;d.stamp.ngRevision=ng?ng->revision:0;
        for(const auto& c:s.customers)d.customers[c.id]=50;
        for(const auto& k:s.externalStarts)d.externalStarts[k.startKey]=2;
        PricingOptions o;o.backend=backend;o.direction=PricingDirection::Bidirectional;
        o.balanceBidirectional=false;o.maxNegativeRoutesPerStart=16;
        DVRP_PricingController reference(data,{});reference.bindNg(ng);
        const auto began=AllocationFault::calls;const auto expected=reference.price(d,o);
        const auto count=AllocationFault::calls-began;
        check(expected.status==PricingStatus::Complete,expected.message);
        for(std::size_t offset=0;offset<count;++offset) {
            DVRP_PricingController p(data,{});p.bindNg(ng);AllocationFault::remaining=long(offset);
            try {
                auto r=p.price(d,o);AllocationFault::remaining=-1;
                check(r.status==PricingStatus::ResourceLimit,"allocation failure did not stop pricing");
                check(r.starts.empty()&&r.candidates.empty(),"partial bidirectional evidence escaped");
            }catch(const std::bad_alloc&) {AllocationFault::remaining=-1;}
            catch(...){AllocationFault::remaining=-1;throw;}
            ++failures;
            const auto retry=p.price(d,o);check(retry.status==PricingStatus::Complete,retry.message);
            check(retry.starts.size()==expected.starts.size(),"retry lost a start");
            for(std::size_t i=0;i<retry.starts.size();++i) {
                check(retry.starts[i].hasFeasibleRoute==expected.starts[i].hasFeasibleRoute,"retry changed route domain");
                if(retry.starts[i].minimumReducedCost)close(*retry.starts[i].minimumReducedCost,*expected.starts[i].minimumReducedCost);
            }
            ++retries;
        }
    }
    check(failures>0&&failures==retries,"fault/retry loop did not run");
    std::cout<<"BIDIRECTIONAL_FAULTS allocation_points="<<failures<<" clean_retries="<<retries<<'\n';
#endif
}
void coefficients() {
    for(auto strategy:strategies)for(bool ngMode:{false,true}) {
        auto s=sample();s.originStart.remainingCapacity=10;
        auto data=std::make_shared<const StageData>(s);auto ng=ngMode?makeNgState(data,1):nullptr;
        BranchContext ctx{9,strategy,{}};
        if(ngMode)ctx.decisions.push_back(ArcDecision{{aggregate(strategy)?-1:0,C(3),C(5)},true});
        RmpOptions o;o.ng=ng;DVRP_RmpController rmp(data,ctx,o,{});
        rmp.addInitialRoutes();rmp.addRoutes({{0,{3,5}},{3,{8}},{42,{}}});
        if(ngMode)rmp.addRoutes({{0,{3,5,3}}});
        const auto before=rmp.columns().size();
        auto lp=rmp.solveLp();check(lp.status==RmpLpStatus::OptimalRmp,lp.message);
        check(lp.dataStatistics.preparedColumns==before,"column structure rebuilt during LP reading");
        check(lp.dataStatistics.verifiedColumns==before,"zero-valued columns skipped");
        auto model=rmp.inspectModel();
        for(const auto& col:rmp.columns())for(const auto& row:model.rows) {
            double expected=0,actual=0;
            if(row.kind==RmpRowKind::Customer)expected=covers(col.route,row.key);
            else if(row.kind==RmpRowKind::ExternalStart)expected=col.route.startKey==row.key;
            else expected=coefficient(col.route,{*row.branch,true},strategy);
            for(const auto& [h,v]:model.columns.at(col.lpColumn).coefficients)if(h==row.lpRow)actual=v;
            close(actual,expected,"independent coefficient vs actual solver");
        }
        rmp.addRoutes({{0,{3,5}},{0,{3,5}}});auto duplicate=rmp.solveLp();
        check(duplicate.modelRevision==lp.modelRevision && duplicate.dataStatistics.preparedColumns==before,"duplicate rebuilt metadata");
        check(*lp.artificialSum<1e-6,"fixture LP not feasible");rmp.enterCostPhase();auto cost=rmp.solveLp();
        check(cost.status==RmpLpStatus::OptimalRmp,cost.message);
        check(cost.dataStatistics.preparedColumns==before,"Phase switch rebuilt row structure");
        check(cost.dataStatistics.preparedRowEntries==lp.dataStatistics.preparedRowEntries,"row cache changed");
        bool bad=false;try{rmp.addRoutes({{0,{8,3}},{0,{9999}}});}catch(const std::exception&){bad=true;}
        check(bad && rmp.columns().size()==before,"invalid batch partially changed RMP");
        auto retry=rmp.solveLp();check(retry.status==RmpLpStatus::OptimalRmp,retry.message);close(*retry.objective,*cost.objective);
        check(retry.dataStatistics.preparedColumns==before,"failed validation built a cache");
    }
}
void registration() {
    StageSolveSession session(sample(),3);
    std::vector<RmpColumn> columns{{0,{3,{8}},2,99},{1,{0,{8}},2,100}};
    const auto first=session.remember(columns);check(first==std::vector<RouteId>({0,1}),"registration order");
    check(session.remember(std::span<const RmpColumn>{}).empty(),"empty span");
    columns.push_back({2,{42,{}},4,101});
    auto tail=session.remember(std::span<const RmpColumn>(columns).subspan(2));
    check(tail==std::vector<RouteId>({2})&&session.routeCount()==3,"incremental registration");
    check(session.remember(columns)==std::vector<RouteId>({0,1,2}),"old vector overload");
    columns.push_back({3,{3,{8}},2,102});check(session.remember(std::span<const RmpColumn>(columns).subspan(3))[0]==0,"duplicate at capacity");
    std::vector<RmpColumn> tooMany{{0,{0,{3,5}},10,1},{1,{42,{3}},8,2}};
    bool stopped=false;try{session.remember(std::span<const RmpColumn>(tooMany));}catch(const RouteCatalogLimit&){stopped=true;}
    check(stopped && session.routeCount()==3,"catalog cap changed prefix");
    NodeState node{{},first,{}};const auto values=session.seeds(node);
    check(values[0].startKey==3 && values[1].startKey==0,"customer/start numeric ID collision");
}
RmpLpResult fakeLp(std::size_t n,std::size_t revision) {
    RmpLpResult p;p.stageId=17;p.modelRevision=revision;p.status=RmpLpStatus::OptimalRmp;p.phase=RmpPhase::Cost;
    p.lambda.assign(n,.5);p.reducedCosts.assign(n,0);p.objective=30;
    RmpDuals d;d.stageId=p.stageId;d.modelRevision=revision;d.customers={{3,1},{5,2}};p.duals=d;return p;
}
void snapshots() {
    std::vector<RmpColumn> cols{{0,{0,{3}},20,3},{1,{3,{5,8}},12,4}};
    std::optional<RootCgSnapshot> snap;
    check(RootCgDetail::updateSnapshot(snap,fakeLp(2,1),cols)==2,"initial copy");
    auto bound=RootCgBound{};bound.lowerBound=17;snap->bound=bound;
    cols.push_back({2,{0,{8}},2,5});const auto next=fakeLp(3,2);
    std::size_t failures=0;
#if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0
    // MSVC checked iterators allocate proxies even inside noexcept vector moves.
    // Exhaustive global allocation injection belongs to the Release configuration.
    for(long offset=0;offset<256;++offset) {
        auto attempt=snap;
        AllocationFault::remaining=offset;bool failed=false;
        try{RootCgDetail::updateSnapshot(attempt,next,cols);}catch(const std::bad_alloc&){failed=true;}
        catch(...){AllocationFault::remaining=-1;throw;}
        AllocationFault::remaining=-1;
        if(failed){++failures;check(!attempt || (attempt->columns.size()==2 && attempt->lp.lambda.size()==2
            && attempt->lp.modelRevision==1 && attempt->bound && attempt->bound->lowerBound==17),"partial snapshot after allocation failure");}
        else {check(attempt->columns.size()==3&&attempt->lp.modelRevision==2&&!attempt->bound,"new snapshot commit");break;}
    }
    check(failures>=3,"allocation failure loop not exercised");
#else
    std::cout<<"Global allocation faults: exercised in Release, not with MSVC checked iterators\n";
#endif
    check(RootCgDetail::updateSnapshot(snap,next,cols)==1,"copied old prefix");
    auto phase=next;phase.modelRevision=3;phase.phase=RmpPhase::Feasibility;
    check(RootCgDetail::updateSnapshot(snap,phase,cols)==0,"same columns copied on phase transition");
    auto bad=phase;bad.context.nodeId=999;bool rejected=false;
    try{RootCgDetail::updateSnapshot(snap,bad,cols);}catch(const std::exception&){rejected=true;}
    check(rejected && snap->lp.context.nodeId!=999,"cross-node snapshot prefix accepted");
    std::optional<RootCgSnapshot> empty;
#if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0
    AllocationFault::remaining=0;
    try{RootCgDetail::updateSnapshot(empty,next,cols);}catch(const std::bad_alloc&){}
    AllocationFault::remaining=-1;check(!empty,"partial first snapshot");
#endif
    snap.reset();check(RootCgDetail::updateSnapshot(snap,bad,cols)==3,"fresh model cannot rebuild snapshot");
    cols.clear();check(snap->columns.size()==3 && snap->columns[1].route.customerSequence.size()==2,"snapshot aliases model");
    std::cout<<"snapshot allocation points checked="<<failures<<'\n';
}
void incremental() {
    for(auto backend:backends)for(bool ng:{false,true}) {
        auto s=fractional();RootCgOptions o(backend);o.ng.enabled=ng;o.ng.initialSize=8;
        const auto r=DVRP_RootCgController{}.solve(s,o);check(r.status==RootCgStatus::LpConverged,r.message);
        auditSnapshot(s,*r.snapshot);close(*r.snapshot->lp.objective,30);
        std::size_t registered=0,copied=0;bool noCopy=false;
        for(const auto& it:r.iterations){registered+=it.registeredColumns;copied+=it.copiedSnapshotColumns;
            noCopy|=it.copiedSnapshotColumns==0;check(it.rmpData.preparedColumns==it.columnsBefore,"metadata recomputed");
            check(it.rmpData.verifiedColumns==it.columnsBefore,"missing LP verification");}
        check(noCopy && registered==r.snapshot->columns.size() && copied==registered,"not actually incremental");
        auto added=std::find_if(r.iterations.begin(),r.iterations.end(),[](const auto& it){return it.addedColumns>0;});
        check(added!=r.iterations.end(),"fixture did not add columns");o.maxIterations=added->iteration;
        const auto stop=DVRP_RootCgController{}.solve(s,o);
        check(stop.status==RootCgStatus::IterationLimit && stop.snapshot,"missing interrupted snapshot");
        auditSnapshot(s,*stop.snapshot);check(stop.snapshot->columns.size()==added->columnsBefore
            && stop.inheritableRoutes.size()==added->columnsAfter,"old lambda / new pool mixed on interruption");
        o.maxIterations=10000;StageSolveSession tiny(s,3);
        const auto cap=DVRP_NodeSolver{}.solve(tiny,NodeState{},o);
        check(cap.status==RootCgStatus::ResourceLimit && cap.snapshot && tiny.routeCount()==3,"deferred registration bypassed cap");
        auditSnapshot(s,*cap.snapshot);
    }
}
void rebuild() {
    auto s=fractional();s.originStart.remainingCapacity=4;s.customers.push_back({17,{10,0},1,0,90,0});
    for(auto backend:backends) {
        StageSolveSession session(s);auto ng=makeNgState(session.data(),1);
        NodeState node{{4,BranchStrategy::StartUndirectedEdge,{}},session.remember({{0,{0,{3,5,3,5}},20,0},{1,{0,{8,17,8,17}},20,1}}),ng};
        RootCgOptions o(backend);o.addInitialRoutes=false;o.ng.enabled=true;o.ng.initialSize=1;
        o.ng.maxAugmentationRounds=0;o.ng.mandatoryRoundsBeforeFull=0;
        const auto r=DVRP_NodeSolver{}.solve(session,node,o);check(r.status==RootCgStatus::LpConverged,r.message);
        check(r.ngFullFallbacks>0&&r.ngFilteredColumns>0,"ng rebuild not exercised");auditSnapshot(s,*r.snapshot);
        const auto inherited=session.seeds({node.context,r.inheritableRoutes,r.ng});
        check(inherited.size()==r.snapshot->columns.size(),"old mapping survived rebuild");
        for(std::size_t j=0;j<inherited.size();++j)check(inherited[j].customerSequence==r.snapshot->columns[j].route.customerSequence,"route ID not model column ID");
        check(ng->revision==1,"parent ng changed");
        auto first=std::find_if(r.iterations.begin(),r.iterations.end(),[](const auto& it){return it.action=="mandatory ng refinement";});
        check(first!=r.iterations.end(),"missing rebuild iteration");o.maxIterations=first->iteration;
        auto stop=DVRP_NodeSolver{}.solve(session,node,o);check(stop.status==RootCgStatus::IterationLimit&&!stop.snapshot&&stop.retainedLowerBound,"stale snapshot after rebuild stop");
        o.maxIterations=10000;auto retry=DVRP_NodeSolver{}.solve(session,node,o);check(retry.status==RootCgStatus::LpConverged,retry.message);
    }
}
#endif
void random() {
    std::mt19937 rng(20261116);std::size_t runs=0,augments=0;
    const BranchStrategy modes[]{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,BranchStrategy::StartUndirectedEdge,
        BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge};
    for(int trial=0;trial<100;++trial){const auto s=randomStage(rng,trial);const auto all=enumerateStage(s);const auto mip=solveFullMip(all);
        for(auto strategy:modes)for(auto backend:backends)for(bool ng:{false,true}) {
            if(strategy==BranchStrategy::RyanFoster&&ng)continue;
            BpOptions o(strategy,backend);o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1+trial%2;
            try{const auto r=DVRP_BpController{}.solve(s,o);++runs;augments+=r.ngAugmentations+r.ngMandatoryAugmentations;
                if(mip.solution.status==SolveStatus::Infeasible)check(r.status==BpStatus::Infeasible,r.message);
                else{check(r.status==BpStatus::Optimal&&r.incumbent&&r.upperBound&&r.lowerBound,r.message);
                    close(*r.upperBound,*mip.routeCost,"BP vs independent full MIP");
                    check(*r.lowerBound<=*mip.routeCost+1e-7,"invalid bound");auditRoutes(all,r.incumbent->routes,*mip.routeCost);}
                check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"model lifetime");
                std::cout<<"CASE "<<trial<<' '<<int(strategy)<<' '<<int(backend)<<' '<<ng<<' '<<bpStatusName(r.status)<<' '<<std::setprecision(16)<<r.upperBound.value_or(-1)<<'\n';
            }catch(const std::exception& e){saveFailure(s,trial);throw std::runtime_error("seed=20261116 trial="+std::to_string(trial)+" "+e.what());}
        }
    }check(runs==1800,"18 configurations missing");std::cout<<"random BP checks="<<runs<<" ng augmentations="<<augments<<'\n';
}
// Independent physical-route replay, not the production VisitSchedule or distance settlement.
void auditDynamic(const std::vector<std::vector<double>>& input,double capacity,const SimulationResult& result) {
    struct Leg {int customer;double depart,arrive,complete,length;};
    std::map<int,std::vector<Leg>> plans;int nextVehicle=1;double actual=0;
    std::map<int,std::vector<double>> rows;for(const auto& row:input)rows.emplace(int(row[0]),row);
    for(std::size_t i=0;i<result.stages.size();++i) {
        const auto& record=result.stages[i];check(record.executed,"unexecuted result in successful dynamic run");
        const auto& s=record.problem;std::map<int,int> coverage,external;
        for(const auto& c:s.customers)coverage[c.id]=0;
        for(const auto& k:s.externalStarts)external[k.startKey]=0;
        double stageCost=0;
        for(const auto& route:record.solution.routes) {
            auto k=s.originStart;int vehicle=route.startKey;
            if(vehicle){auto it=std::find_if(s.externalStarts.begin(),s.externalStarts.end(),[&](const auto& x){return x.startKey==vehicle;});
                check(it!=s.externalStarts.end(),"unknown external in dynamic audit");k=*it;++external.at(vehicle);
                auto& plan=plans.at(vehicle);const auto anchor=std::find_if(plan.begin(),plan.end(),[&](const auto& l){return l.customer==k.locationCustomerId;});
                check(anchor!=plan.end(),"external anchor missing from previous physical plan");close(anchor->complete,k.startTime,"commitment completion changed");
                plan.erase(anchor+1,plan.end());
            } else vehicle=nextVehicle++;
            auto& plan=plans[vehicle];Location pos=k.location;double time=k.startTime,load=0,cost=0;
            std::set<int> visited;
            for(int id:route.customerSequence){check(visited.insert(id).second,"duplicate in executed route");++coverage.at(id);
                const auto& row=rows.at(id);check(row[7]<=s.currentTime,"served undisclosed customer");
                Location destination{row[1],row[2]};const double length=NgOracle::distance(pos,destination);
                const double arrive=time+length,begin=std::max(arrive,row[4]);load+=row[3];
                check(begin<=row[5]+1e-6&&load<=k.remainingCapacity+1e-6,"dynamic resource audit");
                plan.push_back({id,time,arrive,begin+row[6],length});time=begin+row[6];pos=destination;cost+=length;
            }
            const double length=NgOracle::distance(pos,s.returnDepot.location);
            check(time+length<=s.returnDepot.deadline+1e-6,"late return");plan.push_back({0,time,time+length,time+length,length});
            stageCost+=cost+length;
        }
        for(auto [id,n]:coverage)check(n==1,"dynamic customer coverage");for(auto [id,n]:external)check(n==1,"dynamic external coverage");
        close(stageCost,record.routeCost,"stage cost from independent arcs");
        double until=i+1<result.stages.size()?result.stages[i+1].problem.currentTime:0;
        if(i+1==result.stages.size())for(const auto& [id,plan]:plans)until=std::max(until,plan.back().arrive);
        double increment=0;
        for(const auto& [id,plan]:plans)for(const auto& l:plan)if(l.arrive>l.depart)
            increment+=l.length*std::max(0.,std::min(until,l.arrive)-std::max(s.currentTime,l.depart))/(l.arrive-l.depart);
        close(increment,record.actualDistanceToNextEvent,"independent event interval travel");actual+=increment;
    }
    std::map<int,int> served;
    for(const auto& [id,plan]:plans){double load=0;for(const auto& l:plan)if(l.customer){++served[l.customer];load+=rows.at(l.customer)[3];}
        check(load<=capacity+1e-6,"physical vehicle capacity across replanning");}
    for(const auto& [id,row]:rows)if(id)check(served[id]==1,"physical customer served twice/missing");
    close(actual,result.finalState.cumulativeActualDistance,"physical trajectory total");
}
int dynamicRun(int argc,char** argv) {
    const bool real=argc==8;
    std::vector<std::vector<double>> input{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    double capacity=100,seconds=30;auto backend=PricingBackend::PlainLabeling;
    if(real){input.clear();std::ifstream in(argv[2]);check(bool(in),"dynamic input missing");std::string line;
        const auto n=std::stoul(argv[3]);check(n>0&&n<=100,"dynamic subset guard");
        while(std::getline(in,line)){std::istringstream row(line);std::vector<double> v;double x;while(row>>x)v.push_back(x);
            if(v.size()==2)capacity=v[1];else if(v.size()==8&&v[0]<=n)input.push_back(v);}
        check(input.size()==n+1,"dynamic prefix missing rows");seconds=std::stod(argv[4]);backend=std::string(argv[5])=="plain"?PricingBackend::PlainLabeling:PricingBackend::BucketGraph;
    }
    BpOptions o(BranchStrategy::StartDirectedArc,backend);o.nodeCg.ng.enabled=true;
    o.timeLimitSeconds=o.nodeCg.timeLimitSeconds=o.nodeCg.rmp.timeLimitSeconds=o.nodeCg.pricing.timeLimitSeconds=seconds;
    if(real)o.nodeCg.ng.enabled=std::string(argv[6])=="ng";
    std::ofstream file;if(real)file.open(argv[7]);std::ostream& log=real?file:std::cout;
    auto r=DVRP_SimulationController{}.run(DynamicController(input,capacity,"cg_data_dynamic"),o,&log);
    if(r.status==SimulationStatus::Completed){auditDynamic(input,capacity,r);if(!real)close(r.finalState.cumulativeActualDistance,28);}
    else check(r.status==SimulationStatus::StoppedTimeLimit,"dynamic failure: "+r.message);
    std::size_t ext=0;for(const auto& s:r.stages)ext=std::max(ext,s.problem.externalStarts.size());
    log<<"AUDIT status="<<simulationStatusName(r.status)<<" stages="<<r.stages.size()<<" max_external="<<ext<<" seconds="<<r.seconds
        <<" actual="<<r.finalState.cumulativeActualDistance<<" verified="<<(r.status==SimulationStatus::Completed)<<'\n';
    if(real)std::cout<<"dynamic "<<simulationStatusName(r.status)<<" seconds="<<r.seconds<<" stages="<<r.stages.size()<<" max_external="<<ext<<'\n';
    return r.status==SimulationStatus::Completed?0:4;
}
}
int main(int argc,char** argv){
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
#endif
try{if(argc>1&&std::string(argv[1])=="dynamic")return dynamicRun(argc,argv);check(argc==2,"case required");const std::string which=argv[1];
    if(which=="random")random();
#ifndef DVRP_CG_DATA_BASELINE
    else if(which=="coefficients")coefficients();else if(which=="registration")registration();
    else if(which=="snapshots")snapshots();else if(which=="incremental")incremental();else if(which=="rebuild")rebuild();
    else if(which=="bidirectional-faults")bidirectionalFaults();
#endif
    else throw std::runtime_error("unknown test case");std::cout<<"CG data test passed: "<<which<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
