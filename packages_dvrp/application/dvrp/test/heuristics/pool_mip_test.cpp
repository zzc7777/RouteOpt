// A05 restricted-pool IP tests. Independent route enumeration and small exact-
// cover DP are the oracle; no production route/branch validator is used below.
#include "../cuts/cut_test_support.hpp"
#include "pool_mip.hpp"
#include "node_cg_internal.hpp"
#include "simulation_controller.hpp"
#include <iostream>
#include <limits>
#include <map>
#include <sstream>

using namespace CutTest;
namespace CG=RouteOpt::Application::DVRP::NodeCgDetail;
namespace {
bool same(const StageRoute& a,const StageRoute& b){return a.startKey==b.startKey&&a.customerSequence==b.customerSequence;}
bool permits(const StageRoute& r,const BranchContext& c){
    if(c.strategy!=BranchStrategy::RyanFoster)return allowed(r,c);
    auto member=[&](const RfElement& x){return x.kind==RfElementKind::ExternalStart?r.startKey==x.key:std::find(r.customerSequence.begin(),r.customerSequence.end(),x.key)!=r.customerSequence.end();};
    for(const auto& d:c.decisions){const auto& q=std::get<RfDecision>(d);const bool a=member(q.first),b=member(q.second);if(q.together?a!=b:a&&b)return false;}return true;
}
std::vector<RmpColumn> columns(const EnumeratedStage& all){std::vector<RmpColumn> out;
    for(const auto& r:all.routes())out.push_back({out.size(),r.route,r.cost,int(out.size()+1)});return out;}
std::vector<StageRoute> onlyRoutes(const std::vector<RmpColumn>& pool){std::vector<StageRoute> out;for(const auto& c:pool)out.push_back(c.route);return out;}
void audit(const EnumeratedStage& all,const IntegerWitness& w,const BranchContext& ctx={}){
    std::map<int,int> customers,starts;double cost=0;check(w.stageId==all.problem().stageId,"witness stage");
    for(const auto& c:all.problem().customers)customers[c.id]=0;for(const auto& k:all.problem().externalStarts)starts[k.startKey]=0;
    for(const auto& r:w.routes){auto found=std::find_if(all.routes().begin(),all.routes().end(),[&](const auto& x){return same(x.route,r);});
        check(found!=all.routes().end()&&permits(r,ctx),"witness not in independently feasible restricted route universe");cost+=found->cost;
        for(int id:r.customerSequence)++customers.at(id);if(r.startKey)++starts.at(r.startKey);}
    for(auto [id,n]:customers)check(n==1,"integer customer coverage");for(auto [id,n]:starts)check(n==1,"external direct-return/coverage");
    close(cost,w.routeCost);close(cost+all.problem().fixedCostAfterTau,w.totalPlannedCost);
}
std::optional<double> independentPoolIp(const EnumeratedStage& all,const BranchContext& ctx,const std::vector<RmpColumn>& pool){
    const auto& s=all.problem();std::map<int,unsigned> customers,starts;unsigned rows=0;
    for(const auto& c:s.customers)customers[c.id]=rows++;for(const auto& k:s.externalStarts)starts[k.startKey]=rows++;
    check(rows<=10,"small exact-cover oracle guard");const unsigned full=(1u<<rows)-1;
    std::vector<std::pair<unsigned,double>> usable;
    for(const auto& r:all.routes())if(permits(r.route,ctx)&&std::any_of(pool.begin(),pool.end(),[&](const auto& c){return same(r.route,c.route);})){unsigned mask=0;
        for(int id:r.route.customerSequence)mask|=1u<<customers.at(id);if(r.route.startKey)mask|=1u<<starts.at(r.route.startKey);usable.emplace_back(mask,r.cost);}
    const double inf=std::numeric_limits<double>::infinity();std::vector<double> dp(full+1,inf);dp[0]=0;
    for(unsigned mask=0;mask<full;++mask)if(std::isfinite(dp[mask])){unsigned first=0;while(mask&(1u<<first))++first;
        for(auto [route,cost]:usable)if((route&(1u<<first))&&!(route&mask))dp[mask|route]=std::min(dp[mask|route],dp[mask]+cost);}
    return std::isfinite(dp[full])?std::optional<double>(dp[full]):std::nullopt;
}
void released(const PoolMipResult& r){check(r.modelsCreated==r.modelsDestroyed&&r.environmentsCreated==r.environmentsDestroyed,"pool model/environment leaked");}
PoolMipOptions enabled(){PoolMipOptions o;o.enabled=true;o.timeLimitSeconds=10;o.maxSecondsPerStage=30;return o;}
PoolMipResult solveAudit(const StageProblem& s,const BranchContext& ctx,const std::vector<RmpColumn>& pool){
    const auto all=enumerateStage(s);const auto expected=independentPoolIp(all,ctx,pool);auto r=solvePoolMip(s,ctx,pool,enabled(),10);released(r);
    if(expected){check(r.status==PoolMipStatus::Feasible&&r.witness,r.message);audit(all,*r.witness,ctx);close(r.witness->routeCost,*expected);}
    else check(r.status==PoolMipStatus::PoolInfeasible&&!r.witness,"restricted-pool infeasibility mishandled");return r;
}
void fractionalCase(){
    const auto s=fractional();const auto all=enumerateStage(s);const auto full=columns(all);
    close(*solveFullLp(all).routeCost,30);close(*solveFullMip(all).routeCost,40);
    auto r=solveAudit(s,{},full);close(r.witness->routeCost,40);check(r.modelsCreated==1&&r.environmentsCreated==1,"pool must own separate model/environment");
    check(!r.inspectionRounds&&!r.fixedColumns,"heuristic pool unexpectedly ran enumeration inspection");
    auto singles=full;std::erase_if(singles,[](const auto& c){return c.route.customerSequence.size()!=1;});
    auto inspected=solvePoolMip(s,{},full,enabled(),10,nullptr,PoolInspection{40,singles});
    released(inspected);
    check(inspected.witness && inspected.inspectionRounds>=2 && inspected.inspectionAdded>0,
          "negative pair columns were not inspected");
    close(inspected.witness->routeCost,40);audit(all,*inspected.witness);
    check(!inspected.fixedColumns,"a tied optimal cover was removed");
    auto spread=s;spread.customers.back().location={-10,0};
    const auto separated=enumerateStage(spread);const auto ordered=columns(separated);
    const auto opt=independentPoolIp(separated,{},ordered);check(opt.has_value(),"missing exact cover");
    auto priced=solvePoolMip(spread,{},ordered,enabled(),10,nullptr,PoolInspection{*opt,{}});
    released(priced);
    check(priced.fixedColumns>0 && priced.witness && priced.poolLowerBound &&
          *priced.poolLowerBound<=*opt,"failed to fix expensive routes safely");
    audit(separated,*priced.witness);close(priced.witness->routeCost,*opt);
    auto pairs=full;std::erase_if(pairs,[](const auto& c){return c.route.customerSequence.size()!=2;});
    r=solveAudit(s,{},pairs);check(r.status==PoolMipStatus::PoolInfeasible,"pair-only pool has no integer cover");
    StageSolveSession session(s);NodeState node{{0,BranchStrategy::StartDirectedArc,{}},session.remember(pairs)};
    RootCgOptions o(PricingBackend::PlainLabeling);o.addInitialRoutes=false;o.poolMip=enabled();
    auto cg=DVRP_NodeSolver{}.solve(session,node,o);check(cg.status==RootCgStatus::LpConverged&&cg.snapshot,"pool infeasible was turned into whole-node infeasibility");close(*cg.snapshot->lp.routeCost,30);
    std::size_t seen=0;for(const auto& it:cg.iterations)if(it.poolMip){seen+=it.poolMip->status==PoolMipStatus::PoolInfeasible;check(!it.poolMip->witness,"iteration duplicates retained witness");}
    check(seen>0,"actual CG did not observe restricted-pool infeasibility");
    std::cout<<"LP=30 fullIP=40 pairPool=infeasible CG=LpConverged\n";
}
void external(){
    auto s=sample();s.fixedCostAfterTau=7.25;s.externalStarts[0].remainingCapacity=0;s.externalStarts[1].remainingCapacity=1;s.externalStarts[1].startTime=20;
    const auto all=enumerateStage(s);auto pool=columns(all);auto r=solveAudit(s,{},pool);
    check(std::any_of(r.witness->routes.begin(),r.witness->routes.end(),[](const auto& x){return x.startKey==3&&x.customerSequence.empty();}),"zero-capacity external not returned");
    const auto price=r.witness->routeCost;
    const auto inspected=solvePoolMip(s,{},pool,enabled(),10,nullptr,PoolInspection{price,{}});
    released(inspected);check(inspected.witness&&inspected.inspectionRounds,"missing inspected external cover");
    close(inspected.witness->routeCost,price);audit(all,*inspected.witness);
    // A restricted, infeasible seed LP is not an infeasibility certificate.
    auto sparse=solvePoolMip(s,{},pool,enabled(),10,nullptr,PoolInspection{price,std::span(pool).first(1)});
    released(sparse);check(sparse.witness && sparse.inspectionRounds,"seed LP failure pruned a valid external cover");
    close(sparse.witness->routeCost,price);
    // Both source key 3/customer 3 and source key 42/late, smaller capacity are distinct.
    s.customers.clear();r=solveAudit(s,{},columns(enumerateStage(s)));check(r.witness->routes.size()==2,"external-only routes missing");
    s.externalStarts.clear();r=solveAudit(s,{},{});close(r.witness->routeCost,0);
    auto x=sample();x.externalStarts.clear();x.originStart.remainingCapacity=1;auto rx=solveAudit(x,{},columns(enumerateStage(x)));
    check(rx.witness->routes.size()==3,"origin vehicle count was limited");
    std::cout<<"external resources/empty return/ID collision/unlimited origin verified\n";
}
void restrictions(){
    auto s=sample();const auto all=enumerateStage(s);auto pool=columns(all);std::size_t count=0,rejected=0;
    pool.push_back({777,{0,{3,5,3}},-999,-7}); // Temporary non-elementary ng column.
    for(auto strategy:strategies)for(bool use:{false,true}){
        BranchContext context{31,strategy,{ArcDecision{projectArc(3,C(3),C(5),strategy),use}}};
        auto r=solveAudit(s,context,pool);rejected+=r.rejectedColumns;++count;
        auto source=context;source.decisions={ArcDecision{projectArc(3,S,D,strategy),use}};r=solveAudit(s,source,pool);rejected+=r.rejectedColumns;++count;
    }
    for(bool together:{false,true})for(bool vehicle:{false,true}){
        BranchContext c{17,BranchStrategy::RyanFoster,{RfDecision{{RfElementKind::Customer,3},{vehicle?RfElementKind::ExternalStart:RfElementKind::Customer,vehicle?3:5},together}}};
        auto r=solveAudit(s,c,pool);rejected+=r.rejectedColumns;++count;
    }
    check(count==20&&rejected>0,"restricted-route filtering not exercised");std::cout<<"restricted pool exact-cover comparisons="<<count<<" rejected="<<rejected<<'\n';
}
void boundaries(){
    const auto s=fractional();const auto all=enumerateStage(s);auto pool=columns(all);const auto original=pool;
    for(auto& c:pool){c.cost=std::numeric_limits<double>::quiet_NaN();c.id=999;c.lpColumn=-77;}
    pool.push_back(pool.front());pool.push_back({2,{0,{3,3}},-10,100});pool.push_back({9,{999,{3}},-999,100});pool.push_back({8,{0,{999}},0,0});
    const auto sanitized=solveAudit(s,{},pool);close(sanitized.witness->routeCost,40);check(sanitized.duplicateColumns==1&&sanitized.rejectedColumns>=3,"cached column identity/cost or bad-route rejection failed");
    auto o=enabled();auto zero=solvePoolMip(s,{},original,o,0);check(zero.status==PoolMipStatus::TimeLimit&&!zero.witness&&zero.modelsCreated==0,"zero budget called solver or supplied witness");released(zero);
    o.timeLimitSeconds=0;zero=solvePoolMip(s,{},original,o,10);check(zero.status==PoolMipStatus::TimeLimit&&!zero.witness,"per-call zero budget ignored");
    o=enabled();o.maxColumns=original.size()-1;auto capped=solvePoolMip(s,{},original,o,10);check(capped.status==PoolMipStatus::ResourceLimit&&!capped.witness&&capped.modelsCreated==0,"column cap silently truncated pool");released(capped);
    o=enabled();o.maxNonzeros=1;capped=solvePoolMip(s,{},original,o,10);check(capped.status==PoolMipStatus::ResourceLimit&&!capped.witness&&capped.modelsCreated==0,"nonzero cap silently truncated pool");released(capped);
    for(int fault=0;fault<5;++fault){o=enabled();if(fault==0)o.timeLimitSeconds=-1;if(fault==1)o.maxSecondsPerStage=std::numeric_limits<double>::quiet_NaN();if(fault==2)o.minLpInterval=0;if(fault==3)o.minNewColumns=0;if(fault==4)o.timeLimitSeconds=std::numeric_limits<double>::infinity();
        bool threw=false;try{validatePoolMipOptions(o);}catch(const std::exception&){threw=true;}check(threw,"invalid pool options accepted");}
    auto invalid=s;invalid.originStart.remainingCapacity=-1;auto bad=solvePoolMip(invalid,{},original,enabled(),10);check(bad.status==PoolMipStatus::Error&&!bad.witness,"invalid stage accepted");released(bad);
    // Existing RMP must remain continuous and retain its current LP/dual identity.
    StageSolveSession session(s);auto lpModel=session.makeRmp({},{});lpModel->addRoutes(onlyRoutes(original));auto first=lpModel->solveLp();lpModel->enterCostPhase();first=lpModel->solveLp();
    const auto snapshot=lpModel->inspectModel();auto ip=solveAudit(s,{},original);const auto again=lpModel->solveLp();const auto after=lpModel->inspectModel();
    check(snapshot.continuousLp&&after.continuousLp&&first.modelRevision==again.modelRevision&&snapshot.columns.size()==after.columns.size(),"pool IP mutated main LP type/identity");
    close(*first.objective,30);close(*again.objective,30);check(first.duals->stamp==again.duals->stamp,"pool IP changed main dual domain");
    close(*solveFullLp(all).routeCost,30);std::cout<<"budget/caps/dedup/cached-cost distrust/LP isolation verified\n";
}
void schedule(){
    auto o=enabled();o.timeLimitSeconds=1;o.maxSecondsPerStage=5;CG::PoolMipSchedule plan;PoolMipUsage usage;
    check(plan.due(o,usage,10),"first nonempty-pool attempt delayed");plan.record();++usage.calls;usage.seconds=.2;
    check(!plan.due(o,usage,10),"immediate pool retry");plan.costLps=49;plan.newColumns=32;check(!plan.due(o,usage,10),"LP interval ignored");
    plan.costLps=50;plan.newColumns=31;check(!plan.due(o,usage,10),"new-column interval ignored");plan.newColumns=32;check(plan.due(o,usage,10),"exact 50/32 boundary missed");
    plan.record();++usage.calls;plan.costLps+=50;plan.newColumns+=32;check(!plan.due(o,usage,10),"node call cap exceeded");
    CG::PoolMipSchedule another;usage.calls=8;check(!another.due(o,usage,10),"stage call cap ignored");usage.calls=0;usage.seconds=5;check(!another.due(o,usage,10),"stage seconds cap ignored");
    usage={};check(!another.due(o,usage,0),"hard budget ignored");o.enabled=false;check(!another.due(o,usage,10),"disabled pool invoked");
    const auto s=fractional();const auto all=enumerateStage(s);const auto full=columns(all);StageSolveSession session(s);
    NodeState root{{0,BranchStrategy::StartDirectedArc,{}},session.remember(full)};RootCgOptions cg(PricingBackend::PlainLabeling);cg.poolMip=enabled();cg.poolMip.maxCallsPerStage=1;
    cg.poolMip.minLpInterval=1;cg.poolMip.minNewColumns=1;cg.cuts.mode=CutMode::LmSrc;cg.cuts.scope=CutScope::EveryNode;
    const auto a=DVRP_NodeSolver{}.solve(session,root,cg);check(a.status==RootCgStatus::LpConverged,a.message);check(session.poolMipUsage().calls==1,"pool not called before cut rebuild");
    bool rebuilt=false;for(const auto& it:a.iterations)rebuilt|=it.action.find("rebuild")!=std::string::npos;check(rebuilt,"real cut rebuild not exercised");
    auto sibling=root;sibling.context.nodeId=1;const auto b=DVRP_NodeSolver{}.solve(session,sibling,cg);check(b.status==RootCgStatus::LpConverged,b.message);
    check(session.poolMipUsage().calls==1,"sibling/cut rebuild reset stage call cap");for(const auto& it:b.iterations)check(!it.poolMip,"stage-capped sibling invoked pool");
    StageSolveSession next(s);check(next.poolMipUsage().calls==0&&next.poolMipUsage().seconds==0,"next stage inherited pool budget");
    next.poolMipUsage().seconds=cg.poolMip.maxSecondsPerStage;NodeState freshRoot{root.context,next.remember(full)};
    const auto c=DVRP_NodeSolver{}.solve(next,freshRoot,cg);check(c.status==RootCgStatus::LpConverged,c.message);
    for(const auto& it:c.iterations)check(!it.poolMip,"exhausted stage time budget invoked pool");
    // Deterministic actual retry: five co-located unit customers, capacity two.
    // Seed singles and pairs on the first three customers only.  The first
    // Cost LP is 70 and fractional; newly priced pairs reduce it to 50, still
    // fractional, so a second MIP is possible before any cut reconstruction.
    auto five=fractional();for(int id:{11,13}){auto customer=five.customers.front();customer.id=id;five.customers.push_back(customer);}
    const auto fiveAll=enumerateStage(five);const auto fiveFull=columns(fiveAll);close(*solveFullLp(fiveAll).routeCost,50);close(*solveFullMip(fiveAll).routeCost,60);
    auto seeds=fiveFull;std::erase_if(seeds,[](const auto& col){return col.route.customerSequence.size()>1&&std::any_of(col.route.customerSequence.begin(),col.route.customerSequence.end(),[](int id){return id==11||id==13;});});
    std::size_t secondCalls=0,reconstructionCases=0;
    for(auto backend:backends)for(bool cuts:{false,true}){
        StageSolveSession actual(five);NodeState seeded{{0,BranchStrategy::StartDirectedArc,{}},actual.remember(seeds)};
        RootCgOptions retry(backend);retry.addInitialRoutes=false;retry.pricing.maxNegativeRoutesPerStart=16;retry.poolMip=enabled();
        retry.poolMip.minLpInterval=1;retry.poolMip.minNewColumns=1;retry.poolMip.maxCallsPerNode=2;
        if(cuts){retry.cuts.mode=CutMode::LmSrc;retry.cuts.scope=CutScope::EveryNode;}
        const auto trace=DVRP_NodeSolver{}.solve(actual,seeded,retry);check(trace.status==RootCgStatus::LpConverged&&trace.incumbent,trace.message);audit(fiveAll,*trace.incumbent);
        std::size_t costLps=0,newColumns=0,lastLp=0,lastColumns=0,attempts=0;double spent=0;bool sawRebuild=false;
        for(const auto& it:trace.iterations){
            if(it.phase==RmpPhase::Cost&&it.lpStatus==RmpLpStatus::OptimalRmp&&it.artificialSum&&*it.artificialSum<=1e-6)++costLps;
            if(it.poolMip){
                check(!it.integerRouteCost,"pool called although this LP already supplied A01 witness");
                if(attempts){check(costLps-lastLp>=retry.poolMip.minLpInterval,"actual retry skipped LP interval");check(newColumns-lastColumns>=retry.poolMip.minNewColumns,"actual retry skipped new-column interval");++secondCalls;}
                ++attempts;lastLp=costLps;lastColumns=newColumns;spent+=it.poolMip->seconds;released(*it.poolMip);
            }
            // Count only successful additions, before any later reconstruction;
            // columnsBefore/After alone would lose additions at a rebuild.
            newColumns+=it.addedColumns;
            if(it.action.find("rebuild")!=std::string::npos){check(attempts==2,"fixture rebuilt before exercising two real pool calls");sawRebuild=true;}
            check(attempts<=2,"node call quota reset by Phase/cut reconstruction");
        }
        check(attempts==2&&actual.poolMipUsage().calls==2,"second actual same-node MIP was not exercised or stage count reset");close(actual.poolMipUsage().seconds,spent);
        if(cuts){check(sawRebuild,"two-call fixture did not exercise post-call cut reconstruction");++reconstructionCases;}else close(*trace.snapshot->lp.routeCost,50);
    }
    check(secondCalls==4&&reconstructionCases==2,"actual retry/rebuild coverage count");
    std::cout<<"schedule 50LP/32columns/node2/stage8/5sec; actual second calls="<<secondCalls<<" post-call reconstructions="<<reconstructionCases<<"; sibling/stage isolation verified\n";
}
void auditBp(const StageProblem& s,const EnumeratedStage& all,const MipReferenceResult& optimum,const BpResult& r,bool on){
    if(optimum.solution.status==SolveStatus::Infeasible){check(r.status==BpStatus::Infeasible,r.message);return;}
    check(r.status==BpStatus::Optimal&&r.incumbent&&r.lowerBound&&r.upperBound,r.message);audit(all,*r.incumbent);close(*r.upperBound,*optimum.routeCost);
    check(*r.lowerBound<=*optimum.routeCost+1e-6,"pool MIP supplied invalid global lower bound");
    std::size_t calls=0,found=0,improved=0;double seconds=0,mipSeconds=0;
    for(const auto& node:r.nodes)for(const auto& it:node.iterations)if(it.poolMip){++calls;found+=it.poolMipWitnessFound;improved+=it.poolMipImproved;seconds+=it.poolMip->seconds;mipSeconds+=it.poolMip->mipSeconds;
        check(it.phase==RmpPhase::Cost&&!it.poolMip->witness,"pool result outside Cost phase/duplicated witness");released(*it.poolMip);}
    check(r.poolMipCalls==calls&&r.poolMipWitnesses==found&&r.poolMipImprovements==improved,"BP pool event counters");
    close(r.poolMipSeconds,seconds);close(r.poolMipMipSeconds,mipSeconds);if(!on)check(calls==0,"disabled pool was invoked");
    if(found)check(r.firstPoolMipSeconds.has_value(),"first pool witness time missing");(void)s;
}
void random(){
    std::mt19937 rng(20261201);std::size_t runs=0,calls=0;
    for(int trial=0;trial<32;++trial){auto s=randomStage(rng,trial);if(trial==0)s=fractional();const auto all=enumerateStage(s);const auto exact=solveFullMip(all);
        try{for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge})for(auto backend:backends)for(bool on:{false,true}){
            BpOptions o(strategy,backend);o.nodeCg.poolMip.enabled=on;o.nodeCg.poolMip.minLpInterval=1;o.nodeCg.poolMip.minNewColumns=1;
            o.nodeCg.pricing.maxNegativeRoutesPerStart=trial%2?1:16;o.nodeCg.stabilization.enabled=trial%3==0;
            if(strategy!=BranchStrategy::RyanFoster){o.nodeCg.ng.enabled=trial%2;o.nodeCg.ng.initialSize=1;o.nodeCg.cuts.mode=trial%3?CutMode::Both:CutMode::Off;o.nodeCg.cuts.scope=CutScope::EveryNode;
                o.nodeCg.pricing.direction=trial%2?PricingDirection::Bidirectional:PricingDirection::Forward;}
            auto r=DVRP_BpController{}.solve(s,o);auditBp(s,all,exact,r,on);calls+=r.poolMipCalls;++runs;
        }}catch(const std::exception& e){save(s,trial,e.what(),20261201);throw;}}
    check(runs==640&&calls>0,"random pool integration vacuous");std::cout<<"seed=20261201 BP/fullMIP comparisons="<<runs<<" pool calls="<<calls<<'\n';
}
void dynamic(){
    const std::vector<std::vector<double>> rows{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    for(auto backend:backends)for(bool on:{false,true}){BpOptions o(BranchStrategy::StartDirectedArc,backend);o.nodeCg.poolMip.enabled=on;
        o.nodeCg.ng.enabled=true;o.nodeCg.ng.initialSize=1;o.nodeCg.pricing.direction=PricingDirection::Bidirectional;o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.scope=CutScope::EveryNode;
        const auto r=DVRP_SimulationController{}.run(DynamicController(rows,100),o);check(r.status==SimulationStatus::Completed&&r.stages.size()==3,r.message);close(r.finalState.cumulativeActualDistance,28);
        for(std::size_t i=0;i<3;++i){const auto all=enumerateStage(r.stages[i].problem);check(r.solves[i].incumbent.has_value(),"missing stage witness");audit(all,*r.solves[i].incumbent);close(*r.solves[i].upperBound,*solveFullMip(all).routeCost);close(r.stages[i].actualDistanceToNextEvent,i==2?18:5);}}
    // A genuinely fractional first-stage LP lets the pool provide the witness;
    // force a deterministic BP timeout only after the real call returns it.
    auto s=fractional();const auto all=enumerateStage(s);const auto pool=columns(all);StageSolveSession session(s);
    NodeState node{{0,BranchStrategy::StartDirectedArc,{}},session.remember(pool)};RootCgOptions cg(PricingBackend::PlainLabeling);cg.poolMip=enabled();
    cg.cuts.mode=CutMode::LmSrc;cg.cuts.scope=CutScope::EveryNode;
    auto complete=DVRP_NodeSolver{}.solve(session,node,cg);check(complete.status==RootCgStatus::LpConverged,complete.message);
    bool retained=false;for(std::size_t limit=1;limit<complete.iterations.size()+1;++limit){auto small=cg;small.maxIterations=limit;StageSolveSession fresh(s);NodeState seeded{node.context,fresh.remember(pool)};
        auto stop=DVRP_NodeSolver{}.solve(fresh,seeded,small);bool found=false;for(const auto& it:stop.iterations)found|=it.poolMipWitnessFound;
        if(found&&stop.status==RootCgStatus::IterationLimit){check(stop.incumbent.has_value(),"pool witness lost on CG stop");audit(all,*stop.incumbent);retained=true;break;}}
    check(retained,"no actual post-pool interruption prefix tested");
    BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::PlainLabeling);o.nodeCg.poolMip.enabled=true;
    auto stopped=SimulationDetail::runWithSolver(DynamicController(rows,100),o,[](const auto& stage,const auto& options){auto r=DVRP_BpController{}.solve(stage,options);check(r.incumbent.has_value(),"timeout injection requires real witness");r.status=BpStatus::TimeLimit;return r;});
    check(stopped.status==SimulationStatus::StoppedTimeLimit&&stopped.stoppedBp&&stopped.stoppedBp->incumbent&&stopped.stages.size()==1&&!stopped.stages[0].executed,"timed out incumbent dispatched/lost");close(stopped.finalState.cumulativeActualDistance,0);
    std::cout<<"three events distance28; CG post-pool stop retained; dynamic timeout no dispatch\n";
}
}
int main(int argc,char** argv){try{const std::string which=argc>1?argv[1]:"";
    if(which=="fractional")fractionalCase();else if(which=="external")external();else if(which=="restrictions")restrictions();else if(which=="boundaries")boundaries();else if(which=="schedule")schedule();else if(which=="random")random();else if(which=="dynamic")dynamic();else throw std::runtime_error("unknown pool MIP case");
    std::cout<<"PASS pool MIP "<<which<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
