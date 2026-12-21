// A10 integration oracle: full-route masters, original-ID branch/cut
// coefficients and physical replay do not call production branch compilation.
#include "bp_controller.hpp"
#include "../cuts/cut_test_support.hpp"
#include "../cuts/cut_dynamic_audit.hpp"
#include "solver.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <sstream>
using namespace CutTest;
namespace Cuts=RouteOpt::Cuts;
namespace {
std::size_t bpCalls{},nodeCalls{},lpAudits{},witnesses{},dynamicStages{},regenerated{},
    clones{},fallbacks{},basisRestored{},basisRejected{},cleanups{},removed{},cacheSaves{};
constexpr BranchStrategy allStrategies[]{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,
    BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge};
using Key=std::pair<int,std::vector<int>>;
Key key(const StageRoute& r){return {r.startKey,r.customerSequence};}
bool allowedIndependent(const StageRoute& r,const BranchContext& context) {
    if(context.strategy!=BranchStrategy::RyanFoster)return ArcOracle::allowed(r,context);
    auto contains=[&](RfElement e){return e.kind==RfElementKind::ExternalStart?r.startKey==e.key:
        std::find(r.customerSequence.begin(),r.customerSequence.end(),e.key)!=r.customerSequence.end();};
    for(const auto& d:context.decisions){const auto& rf=std::get<RfDecision>(d);
        const bool a=contains(rf.first),b=contains(rf.second);if(rf.together?a!=b:a&&b)return false;}
    return true;
}
std::vector<EnumeratedRoute> fullUniverse(const StageProblem& s,const BranchContext& context,
    const std::shared_ptr<const NgState>& ng) {
    if(ng)return walks(*ng,context);
    const auto all=enumerateStage(s);std::vector<EnumeratedRoute> out;for(const auto& r:all.routes())
        if(allowedIndependent(r.route,context))out.push_back(r);return out;
}
// Independent continuous full master, including ng positive-branch equality
// rows. No production column coefficient, filtering or reduced-cost helper.
std::optional<double> independentLp(const StageProblem& s,const BranchContext& context,
    const std::shared_ptr<const NgState>& ng={},const std::shared_ptr<const CutState>& cuts={}) {
    struct Owner {RouteOpt::Solver s{};Owner(){s.env=nullptr;s.model=nullptr;}
        ~Owner(){if(s.model)s.freeModel();if(s.env)s.freeEnv();}} owner;
    auto api=[](int c){check(c==0,"independent A10 LP API error");};auto& solver=owner.s;
    api(solver.loadEnv(nullptr));api(solver.setEnvOutputFlag(0,true));api(solver.setEnvThreads(1,true));
    api(solver.setEnvTimeLimit(30));api(solver.setEnvFeasibilityTol(1e-8,true));
    api(solver.newModel("a10_independent_master",0,nullptr,nullptr,nullptr,nullptr,nullptr));
    api(solver.setModelSense(RouteOpt::SOLVER_MIN_SENSE));
    std::vector<double> rhs(s.customers.size()+s.externalStarts.size(),1);
    if(ng)for(const auto& d:context.decisions)if(std::get<ArcDecision>(d).use)rhs.push_back(1);
    std::vector<char> senses(rhs.size(),'E');
    if(cuts)for(const auto& c:cuts->definitions){rhs.push_back(c.rhs);senses.push_back('L');}
    ++lpAudits;if(rhs.empty())return 0;
    std::vector<int> zeros(rhs.size());
    api(solver.addConstraints(int(rhs.size()),0,zeros.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr));
    std::vector<int> begin,indices;std::vector<double> values,cost;
    for(const auto& r:fullUniverse(s,context,ng)) {
        begin.push_back(int(indices.size()));cost.push_back(r.cost);int row=0;
        auto add=[&](int value){if(value){indices.push_back(row);values.push_back(value);}++row;};
        for(const auto& c:s.customers)add(covers(r.route,c.id));
        for(const auto& start:s.externalStarts)add(r.route.startKey==start.startKey);
        if(ng)for(const auto& d:context.decisions)if(std::get<ArcDecision>(d).use)
            add(coefficient(r.route,std::get<ArcDecision>(d),context.strategy));
        if(cuts)for(const auto& c:cuts->definitions)add(oracleCut(r.route,*cuts,c));
    }
    std::vector<double> lower(cost.size()),upper(cost.size(),RouteOpt::SOLVER_INFINITY);
    if(!cost.empty())api(solver.addVars(int(cost.size()),int(indices.size()),begin.data(),indices.data(),values.data(),
        cost.data(),lower.data(),upper.data(),nullptr,nullptr));
    api(solver.optimize());int raw=0;api(solver.getStatus(&raw));
    const auto termination=RouteOpt::Solver::classifyStatus(raw,false).termination;
    if(termination==RouteOpt::SolverTermination::Infeasible)return {};
    check(termination==RouteOpt::SolverTermination::Optimal,"independent full LP incomplete");
    double objective=0;api(solver.getObjVal(&objective));return objective;
}
StageProblem odd(int count=3) {
    auto s=fractional();s.stageId=910;s.customers.clear();s.externalStarts.clear();
    for(int i=0;i<count;++i)s.customers.push_back({3+7*i,{10,0},1,0,90,0});return s;
}
void configure(RootCgOptions& o,int mode) {
    o.timeLimitSeconds=40;o.pricing.bucketCount=7;
    o.lpReuse.enabled=mode!=0;o.lpReuse.cloneParentModel=mode==1 || mode==3;
    o.lpReuse.inheritBasis=mode>=2;o.lpReuse.cleanColumns=mode==3;
    o.lpReuse.dualSimplex=mode>=2;
    o.lpReuse.cleanupMinColumns=1;o.lpReuse.cleanupEvery=1;
    o.lpReuse.maxCleanupPasses=2;o.lpReuse.maxColumnsRemoved=100;
}
void collect(const LpReuseStatistics& s) {
    clones+=s.clonedModels;fallbacks+=s.cloneFallbacks;basisRestored+=s.basisRestored;
    basisRejected+=s.basisRejected;cleanups+=s.cleanupCalls;removed+=s.removedColumns;cacheSaves+=s.modelsCached;
    for(double time:{s.modelSeconds,s.basisSeconds,s.cleanupSeconds,s.addColumnsSeconds})check(std::isfinite(time)&&time>=0,"invalid reuse timing");
}
void auditWitness(const StageProblem& s,const IntegerWitness& w) {
    check(w.stageId==s.stageId,"foreign witness stage");auditRoutes(enumerateStage(s),w.routes,w.routeCost);
    for(const auto& r:w.routes)check(allowedIndependent(r,w.context),"integer branch violation");
    close(w.totalPlannedCost,w.routeCost+s.fixedCostAfterTau);++witnesses;
}
void auditNode(StageSolveSession& session,const RootCgResult& r) {
    ++nodeCalls;collect(r.lpReuse);const auto& s=session.data()->stage;
    const auto optimum=independentLp(s,r.context,r.ng,r.cuts);
    if(!optimum){check(r.status==RootCgStatus::LpInfeasible,r.message);return;}
    check(r.status==RootCgStatus::LpConverged && r.snapshot && r.snapshot->bound,r.message);
    const auto& snap=*r.snapshot;const auto& lp=snap.lp;const auto& bound=*snap.bound;
    check(lp.phase==RmpPhase::Cost && lp.duals && lp.objective && lp.artificialSum && *lp.artificialSum<=1e-7,"missing current Cost LP");
    close(*lp.objective,*optimum);check(bound.lowerBound<=*optimum+1e-7,"invalid full-domain lower bound");
    check(bound.modelRevision==lp.modelRevision && bound.stamp==lp.stamp && bound.context==r.context,"stale closure after reuse");
    check(snap.columns.size()==lp.lambda.size() && snap.columns.size()==lp.reducedCosts.size() &&
        snap.columns.size()==r.inheritableRoutes.size(),"post-cleanup model/catalog size mismatch");
    NodeState seed;seed.context=r.context;seed.ng=r.ng;seed.seedRoutes=r.inheritableRoutes;
    const auto routes=session.seeds(seed);check(routes.size()==snap.columns.size(),"catalog mapping lost a retained column");
    std::size_t artificial=s.customers.size()+s.externalStarts.size();
    if(r.ng)for(const auto& d:r.context.decisions)artificial+=std::get<ArcDecision>(d).use;
    for(std::size_t i=0;i<snap.columns.size();++i){const auto& c=snap.columns[i];
        check(c.id==i && c.lpColumn==int(artificial+i),"compacted RMP numbering mismatch");
        check(key(c.route)==key(routes[i]),"stage RouteId confused with model-local ID");
        close(mixedRc({c.route,c.cost},*lp.duals),lp.reducedCosts[i]);}
    bool closed=false;for(const auto& iteration:r.iterations)if(iteration.bound && iteration.modelRevision==lp.modelRevision)
        closed|=iteration.pricingStatus==PricingStatus::Complete && iteration.pricingLevel==PricingLevel::Exact;
    check(closed,"reused model closed without new EXACT");
    if(r.incumbent)auditWitness(s,*r.incumbent);
}
void auditBp(const StageProblem& s,const BpResult& result,const MipReferenceResult& expected) {
    ++bpCalls;collect(result.lpReuse);check(result.solverResources.modelsCreated==result.solverResources.modelsDestroyed &&
        result.solverResources.environmentsCreated==result.solverResources.environmentsDestroyed,"reuse resource leak");
    if(expected.solution.status==SolveStatus::Infeasible){check(result.status==BpStatus::Infeasible,result.message);return;}
    check(result.status==BpStatus::Optimal && result.incumbent && result.lowerBound && result.upperBound,result.message);
    close(*result.upperBound,*expected.routeCost);check(*result.lowerBound<=*expected.routeCost+1e-7,"reused bound exceeds full MIP");
    auditWitness(s,*result.incumbent);
}
NodeState inherit(const RootCgResult& parent,std::size_t id) {
    NodeState node;node.context=parent.context;node.context.nodeId=id;node.seedRoutes=parent.inheritableRoutes;
    node.ng=parent.ng;node.cuts=parent.cuts;node.basis=parent.basis;node.modelToken=parent.modelToken;node.depth=1;
    return node;
}
std::vector<RouteId> seedAll(StageSolveSession& session) {
    const auto all=enumerateStage(session.data()->stage);std::vector<RmpColumn> columns;for(const auto& r:all.routes())
        columns.push_back({columns.size(),r.route,r.cost,int(columns.size())});return session.remember(columns);
}
void fixtures() {
    RootCgOptions defaults(PricingBackend::PlainLabeling);check(!defaults.lpReuse.enabled,"reuse must default OFF");
    const auto s=odd();const auto expected=solveFullMip(enumerateStage(s));close(*expected.routeCost,40);
    std::size_t runs=0;
    for(auto strategy:allStrategies)for(auto backend:backends)for(int mode=0;mode<4;++mode) {
        BpOptions o(strategy,backend);configure(o.nodeCg,mode);
        const auto r=DVRP_BpController{}.solve(s,o);auditBp(s,r,expected);++runs;
        if(!mode)check(!r.lpReuse.cloneAttempts && !r.lpReuse.basisAttempts && !r.lpReuse.cleanupCalls && !r.lpReuse.modelsCached,
            "disabled reuse performed optional operations");
        check(!r.nodes.empty() && r.nodes.front().lpObjective,"fractional root missing");close(*r.nodes.front().lpObjective,30);
    }
    const auto deep=odd(5);const auto exact=solveFullMip(enumerateStage(deep));std::size_t deeper=0;
    for(auto strategy:{BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc})for(auto backend:backends) {
        BpOptions o(strategy,backend);configure(o.nodeCg,3);o.branchTesting.enabled=true;
        auto r=DVRP_BpController{}.solve(deep,o);auditBp(deep,r,exact);++runs;
        for(const auto& n:r.nodes)deeper+=n.depth>=2;
    }
    check(deeper,"no multi-level reuse tree");
    for(auto backend:backends) {
        BpOptions o(BranchStrategy::RyanFoster,backend);configure(o.nodeCg,3);o.inheritParentRoutes=false;
        const auto r=DVRP_BpController{}.solve(s,o);auditBp(s,r,expected);++runs;
        check(!r.inheritedColumns && !r.lpReuse.cloneAttempts && !r.lpReuse.basisAttempts,
            "disabled route inheritance still inherited a parent model/basis");
    }
    std::array<StageProblem,5> edges{sample(),sample(),odd(),odd(),odd()};
    edges[1].customers.front().dueDate=0; // Genuinely infeasible full stage.
    edges[2].customers.clear();edges[2].externalStarts={{3,StartKind::External,99,{2,0},0,0}};
    edges[3].customers.clear();
    // Positive integral capacity/demands remain valid. Each customer can be
    // reached at time 10, but the shortest return is at 20 > the deadline 15.
    edges[4].returnDepot.deadline=15;for(auto& c:edges[4].customers)c.dueDate=15;
    for(const auto& edge:edges){const auto oracle=solveFullMip(enumerateStage(edge));for(bool enabled:{false,true}) {
        BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);configure(o.nodeCg,enabled?3:0);
        auditBp(edge,DVRP_BpController{}.solve(edge,o),oracle);++runs;}}
    check(runs==56,"fixed matrix count");
}
void randomCase() {
    std::mt19937 rng(20261210);std::size_t count=0;
    for(int trial=0;trial<40;++trial) {
        auto s=randomStage(rng,trial);s.stageId=910;
        if(trial%8==0){s=odd();s.externalStarts={{3,StartKind::External,88,{0,0},1,0}};}
        const auto expected=solveFullMip(enumerateStage(s));
        try {
            for(auto backend:backends)for(int mode:{0,3}) {BpOptions o(BranchStrategy::RyanFoster,backend);configure(o.nodeCg,mode);
                auditBp(s,DVRP_BpController{}.solve(s,o),expected);++count;}
            for(std::size_t i=0;i<std::size(strategies);++i)for(auto backend:backends) {
                BpOptions o(strategies[i],backend);configure(o.nodeCg,1+(trial+int(i))%3);
                o.nodeCg.pricing.direction=(trial+int(i))%2?PricingDirection::Bidirectional:PricingDirection::Forward;
                o.nodeCg.ng.enabled=(trial+int(i)/2)%2;o.nodeCg.ng.initialSize=1;
                if(trial%5==0){o.nodeCg.cuts.mode=CutMode::Both;o.nodeCg.cuts.lm.memoryMode=trial%10?Cuts::LmMemoryMode::Node:Cuts::LmMemoryMode::Arc;}
                if(trial%8==0){o.nodeCg.stabilization.enabled=true;o.nodeCg.pricing.safeArcs.enabled=true;}
                auditBp(s,DVRP_BpController{}.solve(s,o),expected);++count;
            }
        }catch(const std::exception& e){save(s,trial,e.what(),20261210);throw;}
    }
    check(count==480,"random matrix count");
}
void cloneBasis() {
    for(auto backend:backends) {
        StageSolveSession session(odd());RootCgOptions o(backend);configure(o,3);o.lpReuse.cleanColumns=false;
        NodeState root;root.context={0,BranchStrategy::RyanFoster,{}};
        const auto parent=DVRP_NodeSolver{}.solve(session,root,o);auditNode(session,parent);
        check(parent.basis && parent.modelToken,"closed parent did not export warm starts");
        auto first=inherit(parent,1);const auto cloned=DVRP_NodeSolver{}.solve(session,first,o);auditNode(session,cloned);
        check(cloned.lpReuse.clonedModels==1 && cloned.lpReuse.basisRestored>0,"compatible parent clone/basis not exercised");
        auto second=inherit(parent,2);const auto sibling=DVRP_NodeSolver{}.solve(session,second,o);auditNode(session,sibling);
        check(sibling.lpReuse.cloneFallbacks>0 && sibling.lpReuse.coldBuilds>0 && sibling.lpReuse.basisRestored>0,
            "evicted sibling did not cold-build with mapped basis");
        auto deficient=inherit(parent,3);deficient.seedRoutes.clear();auto cold=o;
        cold.lpReuse.cloneParentModel=false;cold.addInitialRoutes=false;
        const auto repaired=DVRP_NodeSolver{}.solve(session,deficient,cold);auditNode(session,repaired);
        check(repaired.lpReuse.basisRejected>0,"missing basic columns did not reject basis");
        check(!repaired.iterations.empty() && repaired.iterations.front().phase==RmpPhase::Feasibility &&
            repaired.iterations.front().artificialSum && *repaired.iterations.front().artificialSum>1,"deficient Phase-I pool was not real");
        auto child=inherit(parent,4);child.context.decisions.push_back(RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,10},true});
        const auto branched=DVRP_NodeSolver{}.solve(session,child,o);auditNode(session,branched);
        close(*branched.snapshot->lp.objective,40);check(branched.lpReuse.basisRejected>0,"branch removed basic route but basis accepted");

        // A filtered export, not the cached parent matrix, defines the child pool.
        // Dropping all but one route must force fresh Phase-I work even on a cache hit.
        StageSolveSession aligned(odd());
        o.routeoptSchedule=true;o.routeoptColumnLifecycle=true;o.addInitialRoutes=false;
        root.context={0,BranchStrategy::AggregatedUndirectedEdge,{}};
        root.seedRoutes=seedAll(aligned);
        const auto full=DVRP_NodeSolver{}.solve(aligned,root,o);auditNode(aligned,full);
        check(full.modelToken && full.inheritableRoutes.size()>1,"missing aligned matrix fixture");
        auto filtered=inherit(full,1);filtered.seedRoutes.resize(1);
        const auto seeded=DVRP_NodeSolver{}.solve(aligned,filtered,o);auditNode(aligned,seeded);
        check(seeded.lpReuse.clonedModels==1 && seeded.inheritedColumns==1 &&
            seeded.iterations.front().columnsBefore==1 && seeded.iterations.front().artificialSum.value_or(0)>0,
            "clone resurrected excluded parent columns or inherited feasibility");
        const auto cost=std::find_if(seeded.iterations.begin(),seeded.iterations.end(),
            [](const auto& it){return it.phase==RmpPhase::Cost;});
        check(cost!=seeded.iterations.end() && cost->requestedLpMethod==RmpLpMethod::Barrier,
            "LP reuse disabled aligned LP scheduling");
    }
}
void cleanup() {
    for(auto backend:backends) {
        StageSolveSession session(odd());RootCgOptions o(backend);configure(o,3);o.addInitialRoutes=false;
        NodeState root;root.context={0,BranchStrategy::RyanFoster,{}};root.seedRoutes=seedAll(session);
        const auto initial=session.seeds(root);const auto catalog=session.routeCount();std::map<Key,RouteId> ids;
        for(std::size_t i=0;i<initial.size();++i)ids.emplace(key(initial[i]),root.seedRoutes[i]);
        const auto parent=DVRP_NodeSolver{}.solve(session,root,o);auditNode(session,parent);
        check(parent.lpReuse.removedColumns>=3 && parent.lpReuse.cleanupCalls>0,"positive-RC singleton cleanup never happened");
        check(session.routeCount()==catalog,"cleanup deleted permanent catalog entries");
        std::set<Key> retained;for(const auto& c:parent.snapshot->columns)retained.insert(key(c.route));
        const Key needed{0,{17}};check(!retained.contains(needed),"intended singleton was not deleted");
        auto child=inherit(parent,1);child.context.decisions.push_back(RfDecision{{RfElementKind::Customer,3},{RfElementKind::Customer,10},true});
        const auto solved=DVRP_NodeSolver{}.solve(session,child,o);auditNode(session,solved);close(*solved.snapshot->lp.objective,40);
        bool found=false;for(std::size_t i=0;i<solved.snapshot->columns.size();++i)if(key(solved.snapshot->columns[i].route)==needed) {
            found=true;check(solved.inheritableRoutes[i]==ids.at(needed),"regenerated route changed permanent identity");}
        check(found && session.routeCount()==catalog,"deleted necessary column failed to regenerate");++regenerated;
        check(!solved.iterations.empty() && solved.iterations.front().phase==RmpPhase::Feasibility &&
            solved.iterations.front().artificialSum && *solved.iterations.front().artificialSum>0,"child inherited false Phase-I feasibility");
        for(std::size_t i=0;i<parent.snapshot->columns.size();++i)
            check(key(parent.snapshot->columns[i].route)==key(initial.at(parent.inheritableRoutes[i])),"parent snapshot mutated by child");
    }
}
std::string cutSignature(const std::shared_ptr<const CutState>& state) {
    std::ostringstream out;if(!state)return "none";out<<state->revision;
    for(const auto& c:state->definitions){out<<':'<<c.id<<','<<int(c.memoryMode)<<','<<c.rhs<<','<<c.denominator;
        for(int i:c.customers)out<<'c'<<i;for(int i:c.memory)out<<'m'<<i;for(int i:c.multipliers)out<<'u'<<i;
        for(auto [a,b]:c.arcMemory)out<<'e'<<a<<','<<b;}return out.str();
}
void isolation() {
    for(bool ng:{false,true})for(int cutMode:{1,2}) {
        StageSolveSession session(odd(5));RootCgOptions o(PricingBackend::BucketGraph);configure(o,3);
        o.ng.enabled=ng;o.ng.initialSize=1;o.pricing.direction=PricingDirection::Bidirectional;
        NodeState node;node.context={1,BranchStrategy::StartDirectedArc,{}};
        Cuts::LmSrcSpec spec;spec.customers={3,10,17};
        if(cutMode==1)for(const auto& c:session.data()->stage.customers)spec.memory.push_back(c.id);
        else {spec.memoryMode=Cuts::LmMemoryMode::Arc;for(const auto& a:session.data()->stage.customers)
            for(const auto& b:session.data()->stage.customers)if(a.id<=b.id)spec.arcMemory.emplace_back(a.id,b.id);}
        node.cuts=session.withLmSrcCuts({spec});const auto parent=DVRP_NodeSolver{}.solve(session,node,o);auditNode(session,parent);
        const auto signature=cutSignature(parent.cuts);const auto lambda=parent.snapshot->lp.lambda;
        const auto memories=parent.ng?parent.ng->neighborhoods:std::vector<RouteOpt::routeOptLong>{};
        session.poolMipUsage().calls=3;session.poolMipUsage().seconds=.125;
        auto child=inherit(parent,2);child.context.decisions.push_back(ArcDecision{{0,C(3),C(10)},true});
        const auto solved=DVRP_NodeSolver{}.solve(session,child,o);auditNode(session,solved);
        if(ng)check(solved.lpReuse.cloneFallbacks>0 && solved.lpReuse.basisRejected>0,"ng true-branch row layout reused");
        check(cutSignature(parent.cuts)==signature && parent.snapshot->lp.lambda==lambda &&
            (!parent.ng || parent.ng->neighborhoods==memories),"child mutated parent cuts/ng/LP");
        check(session.poolMipUsage().calls==3 && session.poolMipUsage().seconds==.125,"reuse reset pool MIP budget");
        if(ng) {
            auto newDomain=inherit(parent,5);newDomain.ng=makeNgState(session.data(),session.data()->stage.customers.size());
            const auto widened=DVRP_NodeSolver{}.solve(session,newDomain,o);auditNode(session,widened);
            check(widened.lpReuse.cloneFallbacks>0 && widened.lpReuse.basisRejected>0,"new ng domain admitted old mapped basis");
        }
        auto changed=inherit(parent,3);changed.cuts=session.withRccCuts({{3,10,17}},parent.cuts);
        const auto extra=DVRP_NodeSolver{}.solve(session,changed,o);auditNode(session,extra);
        check(extra.lpReuse.cloneFallbacks>0 && extra.lpReuse.basisRejected>0,"changed cuts did not reject old warm start");
        // A private branch-testing session must not consume or replace the formal cache.
        auto selection=selectCandidate(session.data()->stage,parent.context,parent.snapshot->lp,parent.snapshot->columns);
        if(selection.status==BranchSelectionStatus::CandidateFound) {
            BranchTestingOptions probe;probe.enabled=true;probe.lpCandidates=2;probe.heuristicCandidates=1;probe.exactCandidates=1;
            BranchTestingState history(parent.stageId,parent.context.strategy);
            const auto catalog=session.routeCount(),models=session.resources()->modelsCreated;
            const auto report=testBranchCandidates(session.data(),parent,selection,o,probe,history,0,30,0,{},100000);
            check(!report.samples.empty(),"warm-start isolation probe did no work");
            check(session.routeCount()==catalog && session.resources()->modelsCreated==models && session.poolMipUsage().calls==3,
                "private probe mutated formal reuse state");
            if(report.incumbent)auditWitness(session.data()->stage,*report.incumbent);
            const auto resumed=DVRP_NodeSolver{}.solve(session,inherit(extra,4),o);auditNode(session,resumed);
            check(resumed.lpReuse.clonedModels==1,"private probe evicted formal cached model");
        }
    }
    StageSolveSession first(odd());RootCgOptions o(PricingBackend::PlainLabeling);configure(o,3);
    NodeState root;root.context={1,BranchStrategy::RyanFoster,{}};
    const auto parent=DVRP_NodeSolver{}.solve(first,root,o);auditNode(first,parent);
    auto otherStage=odd();for(auto& c:otherStage.customers)c.location={7,0};
    StageSolveSession other(otherStage);
    auto foreignModel=other.makeRmp(root.context,RmpOptions{});bool rejected=false;
    try{(void)first.cacheModel(std::move(foreignModel),10000);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected,"public cache accepted another StageData with the same numeric stage ID");
    StageSolveSession privateSession(first.data());auto privateModel=privateSession.makeRmp(root.context,RmpOptions{});
    rejected=false;try{(void)first.cacheModel(std::move(privateModel),10000);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected,"public cache accepted private-probe environment despite identical StageData");
    const auto preserved=DVRP_NodeSolver{}.solve(first,inherit(parent,9),o);auditNode(first,preserved);
    check(preserved.lpReuse.clonedModels==1,"rejected foreign cache insertion destroyed valid parent token");
    auto foreign=inherit(parent,2);foreign.seedRoutes.clear();
    const auto result=DVRP_NodeSolver{}.solve(other,foreign,o);auditNode(other,result);close(*result.snapshot->lp.objective,21);
    check(result.lpReuse.cloneFallbacks>0 && result.lpReuse.basisRejected>0,"same numeric stage ID admitted foreign warm start");
}
void limits() {
    const auto s=odd();const auto expected=solveFullMip(enumerateStage(s));
    for(int kind=0;kind<4;++kind) {
        BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);configure(o.nodeCg,3);
        if(kind==0)o.timeLimitSeconds=0;if(kind==1)o.maxNodes=1;
        if(kind==2)o.nodeCg.pricing.maxLabels=0;if(kind==3)o.nodeCg.maxIterations=1;
        const auto r=DVRP_BpController{}.solve(s,o);
        check(r.status!=BpStatus::Optimal && r.status!=BpStatus::Infeasible,"reuse interruption invented proof");
        check(r.solverResources.modelsCreated==r.solverResources.modelsDestroyed,"stopped cached model leak");
        if(r.lowerBound)check(*r.lowerBound<=*expected.routeCost+1e-7,"stopped reused bound invalid");
        if(r.incumbent)auditWitness(s,*r.incumbent);
        if(kind==1)check(r.status==BpStatus::NodeLimit && r.nodesSolved==1,"warm models consumed formal node budget");
        BpOptions retry(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);configure(retry.nodeCg,3);
        auditBp(s,DVRP_BpController{}.solve(s,retry),expected);
    }
    for(int kind=0;kind<3;++kind) {
        StageSolveSession session(s);RootCgOptions o(PricingBackend::PlainLabeling);configure(o,3);
        if(kind==0)o.lpReuse.maxCachedColumns=0;if(kind==1)o.lpReuse.maxCleanupPasses=0;
        if(kind==2)o.lpReuse.cleanupMinColumns=100000;
        NodeState root;root.context={0,BranchStrategy::RyanFoster,{}};root.seedRoutes=seedAll(session);
        const auto r=DVRP_NodeSolver{}.solve(session,root,o);auditNode(session,r);
        if(kind==0)check(!r.modelToken,"cache exceeded zero column budget");
        else check(r.lpReuse.removedColumns==0,"disabled cleanup allowance removed columns");
        auto child=inherit(r,1);const auto retried=DVRP_NodeSolver{}.solve(session,child,o);auditNode(session,retried);
    }
    StageSolveSession session(s);RootCgOptions o(PricingBackend::BucketGraph);configure(o,3);
    NodeState root;root.context={0,BranchStrategy::RyanFoster,{}};root.seedRoutes=seedAll(session);
    for(int kind=0;kind<4;++kind) {
        auto invalid=o;if(kind==0)invalid.lpReuse.maxColumnsRemoved=0;if(kind==1)invalid.lpReuse.cleanupMinColumns=0;
        if(kind==2)invalid.lpReuse.cleanupEvery=0;if(kind==3)invalid.lpReuse.minReducedCost=-1;
        const auto rejected=DVRP_NodeSolver{}.solve(session,root,invalid);
        check(rejected.status==RootCgStatus::Error && !rejected.basis && !rejected.modelToken,"invalid reuse option accepted");
        const auto retry=DVRP_NodeSolver{}.solve(session,root,o);auditNode(session,retry);
    }
    auto shortRun=o;shortRun.maxIterations=2;
    const auto interrupted=DVRP_NodeSolver{}.solve(session,root,shortRun);collect(interrupted.lpReuse);
    check(interrupted.status==RootCgStatus::IterationLimit && interrupted.lpReuse.removedColumns>0 &&
        !interrupted.snapshot && !interrupted.basis && !interrupted.modelToken,"post-cleanup interruption retained obsolete evidence");
    const auto parent=DVRP_NodeSolver{}.solve(session,root,o);auditNode(session,parent);
    auto child=inherit(parent,1);auto zero=o;zero.timeLimitSeconds=0;
    const auto stopped=DVRP_NodeSolver{}.solve(session,child,zero);
    check(stopped.status==RootCgStatus::TimeLimit && !stopped.basis && !stopped.modelToken,"zero-time warm child exported a proof start");
    const auto retry=DVRP_NodeSolver{}.solve(session,child,o);auditNode(session,retry);
    for(std::size_t cap:{0u,1u}) {
        const auto cached=DVRP_NodeSolver{}.solve(session,root,o);auditNode(session,cached);
        check(cached.modelToken && cached.snapshot->columns.size()>cap,"cache-budget fixture too small");
        auto lower=o;lower.lpReuse.maxCachedColumns=cap;
        const auto limited=DVRP_NodeSolver{}.solve(session,inherit(cached,2),lower);auditNode(session,limited);
        check(limited.lpReuse.cloneFallbacks>0 && !limited.lpReuse.clonedModels && !limited.modelToken,
            "same-session smaller cache cap reused/retained oversized model");
        const auto old=DVRP_NodeSolver{}.solve(session,inherit(cached,3),o);auditNode(session,old);
        check(old.lpReuse.cloneFallbacks>0 && !old.lpReuse.clonedModels,"raising cap revived evicted token");
    }
}
void dynamic() {
    using Input=std::vector<std::vector<double>>;
    const Input three{{0,0,0,0,0,1000,0,0},{1,10,0,10,0,900,20,0},{2,12,0,10,0,900,0,5},{3,14,0,10,0,900,0,15}};
    const Input clustered{{0,0,0,0,0,1000,0,0},{1,10,0,1,0,900,20,0},{2,10,0,1,0,900,20,0},
        {3,10,0,1,0,900,20,0},{4,12,0,1,0,900,0,5},{5,14,0,1,0,900,0,15}};
    for(int example=0;example<2;++example)for(int mode=0;mode<4;++mode) {
        const auto& input=example?clustered:three;const double capacity=example?2:100;
        BpOptions o(mode==0?BranchStrategy::RyanFoster:strategies[mode-1],mode%2?PricingBackend::BucketGraph:PricingBackend::PlainLabeling);
        configure(o.nodeCg,mode);o.nodeCg.ng.enabled=mode>=2;o.nodeCg.ng.initialSize=1;
        if(mode==3)o.nodeCg.pricing.direction=PricingDirection::Bidirectional;
        std::size_t calls=0;
        const auto run=SimulationDetail::runWithSolver(DynamicController(input,capacity),o,
            [&](const StageProblem& s,const BpOptions& options){auto result=DVRP_BpController{}.solve(s,options);
                auditBp(s,result,solveFullMip(enumerateStage(s)));++calls;++dynamicStages;return result;});
        check(run.status==SimulationStatus::Completed && calls==3,run.message);auditDynamic(input,capacity,run);
        if(!example)close(run.finalState.cumulativeActualDistance,28);
    }
    BpOptions o(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);configure(o.nodeCg,3);
    for(bool keep:{false,true}) {
        const auto stopped=SimulationDetail::runWithSolver(DynamicController(clustered,2),o,
            [&](const StageProblem& s,const BpOptions& options){auto result=DVRP_BpController{}.solve(s,options);
                auditBp(s,result,solveFullMip(enumerateStage(s)));result.status=BpStatus::TimeLimit;
                if(!keep){result.incumbent.reset();result.upperBound.reset();result.totalUpperBound.reset();result.absoluteGap.reset();result.relativeGap.reset();}return result;});
        check(stopped.status==SimulationStatus::StoppedTimeLimit && stopped.stoppedBp,"dynamic timeout did not stop");
        close(stopped.finalState.cumulativeActualDistance,0);check(stopped.finalState.servedCustomerIds.empty(),"warm-start timeout dispatched a route");
        check(stopped.stoppedBp->incumbent.has_value()==keep,"timeout witness retention");
    }
}
}
int main(int argc,char** argv) {
    try {check(argc==2,"case required");const std::string name=argv[1];
        if(name=="fixtures")fixtures();else if(name=="random")randomCase();else if(name=="clone_basis")cloneBasis();
        else if(name=="cleanup")cleanup();else if(name=="isolation")isolation();else if(name=="limits")limits();
        else if(name=="dynamic")dynamic();else throw std::runtime_error("unknown case");
        std::cout<<"PASS "<<name<<" bp_calls="<<bpCalls<<" direct_nodes="<<nodeCalls<<" lp_audits="<<lpAudits
            <<" witnesses="<<witnesses<<" cloned_models="<<clones<<" clone_fallbacks="<<fallbacks
            <<" basis_restored="<<basisRestored<<" basis_rejected="<<basisRejected<<" cleanup_calls="<<cleanups
            <<" removed_columns="<<removed<<" cached_models="<<cacheSaves<<" regenerated_routes="<<regenerated
            <<" dynamic_stages="<<dynamicStages<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
