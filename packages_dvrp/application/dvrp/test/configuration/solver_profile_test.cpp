/* Solver-independent shared-profile checks. RouteOpt DVRP GPL-3.0. */
#include "solver_profile.hpp"
#include <cmath>
#include <functional>
#include <iostream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <vector>
using namespace RouteOpt::Application::DVRP;
namespace {
void check(bool condition,const char* message) {if(!condition)throw std::runtime_error(message);}
SolverArguments parse(std::initializer_list<std::string_view> args) {
    return parseSolverArguments(std::span<const std::string_view>(args.begin(),args.size()));
}
void rejects(std::initializer_list<std::string_view> args,std::string_view message) {
    bool failed=false;
    try{(void)parse(args);}catch(const std::invalid_argument& error){
        failed=true;check(std::string_view(error.what()).find(message)!=std::string_view::npos,"wrong argument error");
    }
    check(failed,"invalid arguments accepted");
}
void defaults() {
    const auto args=parse({"file.txt","--branching","rf","--pricing","plain"});
    BpOptions old(BranchStrategy::RyanFoster,PricingBackend::PlainLabeling);
    check(args.file=="file.txt" && args.profile.name=="legacy","legacy route changed");
    check(solverOptionFields(args.profile.options)==solverOptionFields(old),"legacy options changed");
    check(!args.profile.options.searchCutoff,"legacy supplied a cutoff");
    check(!args.profile.options.enumeration.enabled,"legacy unexpectedly enables enumeration");
    check(!args.profile.options.nodeCg.exactMaxNegativeRoutesPerStart,"legacy exact batch no longer inherits");
    const auto longer=parse({"file.txt","--branching","arc","--pricing","bucket","--stage-seconds","123"});
    check(longer.profile.options.timeLimitSeconds==123 && longer.profile.options.nodeCg.timeLimitSeconds==60,
          "legacy stage option changed nested budget semantics");
    const auto zero=parse({"file.txt","--branching","arc","--pricing","plain","--stage-seconds","0","--max-nodes","0"});
    check(zero.profile.options.timeLimitSeconds==0 && zero.profile.options.maxNodes==0,"zero stop controls rejected");
}
void baseline() {
    const auto actual=parse({"file.txt","--profile","baseline"});
    BpOptions expected(BranchStrategy::StartDirectedArc,PricingBackend::BucketGraph);
    expected.timeLimitSeconds=expected.nodeCg.timeLimitSeconds=expected.nodeCg.rmp.timeLimitSeconds=expected.nodeCg.pricing.timeLimitSeconds=300;
    expected.nodeCg.pricing.direction=PricingDirection::Bidirectional;
    expected.nodeCg.pricing.maxLabels=4000000;
    expected.nodeCg.ng.enabled=true;
    expected.nodeCg.cuts.mode=CutMode::Both;expected.nodeCg.cuts.scope=CutScope::EveryNode;
    check(solverOptionFields(expected)==solverOptionFields(actual.profile.options),"baseline differs from frozen static-gap profile");
    check(!actual.profile.options.searchCutoff,"baseline must be no-u");
    check(!actual.profile.options.nodeCg.exactMaxNegativeRoutesPerStart,"baseline exact batch default changed");
    const auto aligned=makeSolverProfile("aligned");
    auto candidate=expected;
    candidate.enumeration.ngCompletion=true;
    check(!actual.profile.options.enumeration.ngCompletion && !aligned.options.enumeration.enabled,
          "ng completion changed the baseline or activated enumeration by itself");
    candidate.nodeCg.cuts.routeoptSchedule=true;
    candidate.nodeCg.pricing.bidirectionalBucketBounds=true;
    candidate.nodeCg.routeoptSchedule=candidate.nodeCg.softBox=candidate.nodeCg.rmp.relaxCapacity=true;
    candidate.nodeCg.routeoptColumnLifecycle=true;
    candidate.nodeCg.pricing.routeoptSupply=candidate.nodeCg.pricing.frontierJoins=true;
    candidate.nodeCg.pricing.bidirectionalHeuristics=candidate.nodeCg.pricing.resourceCertifiedVisitDominance=true;
    candidate.nodeCg.pricing.maxNegativeRoutesPerStart=30;candidate.nodeCg.exactMaxNegativeRoutesPerStart=1000;
    candidate.nodeCg.lightMaxLabels=candidate.nodeCg.heavyMaxLabels=candidate.nodeCg.pricing.maxLabels;
    candidate.nodeCg.lightTimeLimitSeconds=candidate.nodeCg.heavyTimeLimitSeconds=1e30;
    check(solverOptionFields(aligned.options)==solverOptionFields(candidate),"aligned differs from selected global candidate");
    const auto shared=parse({"file.txt","--profile","aligned","--lm-scope","shared"});
    const auto separate=parse({"file.txt","--profile","aligned","--lm-scope","per-start"});
    check(!shared.profile.options.nodeCg.cuts.lm.perStart &&
          solverOptionsId(shared.profile.options)==solverOptionsId(aligned.options),"shared must preserve A");
    check(separate.profile.options.nodeCg.cuts.lm.perStart &&
          solverOptionsId(separate.profile.options)!=solverOptionsId(aligned.options) &&
          solverOptionFields(separate.profile.options).find("lm_scope=per-start")!=std::string::npos,
          "independent lm scope must be reproducible");
    const auto disabled=parse({"file.txt","--profile","aligned","--mixed-r1c","off"});
    check(solverOptionsId(disabled.profile.options)==solverOptionsId(aligned.options),"mixed off changed profile");
    const auto mixed=parse({"file.txt","--mixed-width","7","--mixed-r1c","on","--profile","aligned"});
    const auto& lm=mixed.profile.options.nodeCg.cuts.lm;
    check(lm.mixedR1c && lm.perStart && lm.mixedBeamWidth==7 && lm.mixedPairsPerStart==8 &&
          solverOptionsId(mixed.profile.options)!=solverOptionsId(separate.profile.options),"mixed options lost");
    const auto pure=parse({"file.txt","--profile","aligned","--initial-cuts","lm","--cuts","lm",
                           "--resource-mode","full","--mixed-r1c","only"});
    check(pure.profile.initialLm && pure.profile.options.nodeCg.cuts.lm.mixedOnly &&
          pure.profile.options.nodeCg.cuts.lm.mixedR1c && !lm.mixedOnly && !mixed.profile.initialLm &&
          solverOptionFields(pure.profile.options).find("mixed_only=true")!=std::string::npos,"mixed-only policy lost");
    const auto compact=parse({"file.txt","--profile","aligned","--initial-cuts","lm","--cuts","lm",
                              "--resource-mode","full","--mixed-r1c","only","--mixed-selection","compact"});
    check(!pure.profile.options.nodeCg.cuts.lm.mixedCompact && compact.profile.options.nodeCg.cuts.lm.mixedCompact &&
          solverOptionsId(compact.profile.options)!=solverOptionsId(pure.profile.options) &&
          solverOptionFields(compact.profile.options).find("mixed_selection=compact")!=std::string::npos,
          "compact selection not isolated");
    check(!separate.profile.options.nodeCg.pricing.backwardCacheBytes,"per-start must not enable the physical cache by default");
    const auto cached=parse({"file.txt","--profile","aligned","--lm-scope","per-start","--backward-cache","on"});
    check(cached.profile.options.nodeCg.pricing.backwardCacheBytes>0 &&
          solverOptionsId(cached.profile.options)!=solverOptionsId(separate.profile.options) &&
          solverOptionFields(cached.profile.options).find("backward_cache_bytes=8388608")!=std::string::npos,
          "backward cache must be visible in configuration");
    rejects({"file.txt","--profile","aligned","--backward-cache","on"},"requires --lm-scope per-start");
    rejects({"file.txt","--profile","aligned","--lm-scope","per-start","--share-backward","off","--backward-cache","on"},"requires --share-backward");
    rejects({"file.txt","--profile","aligned","--lm-scope","per-start","--resource-mode","full","--safe-arcs","on","--backward-cache","on"},"requires --safe-arcs off");
    const auto dual=parse({"file.txt","--profile","aligned","--lm-scope","per-start","--lm-retirement","dual"});
    const auto united=parse({"file.txt","--lm-retirement","union","--profile","aligned","--lm-scope","per-start"});
    check(!separate.profile.options.nodeCg.cuts.management.recheckLmUnion &&
          solverOptionsId(dual.profile.options)==solverOptionsId(separate.profile.options),
          "dual retirement must preserve the existing per-start profile");
    check(united.profile.options.nodeCg.cuts.management.recheckLmUnion &&
          solverOptionsId(united.profile.options)!=solverOptionsId(dual.profile.options),
          "union retirement missing from profile identity");
    std::ostringstream config;
    writeEffectiveSolverProfile(config,united.profile,"CPLEX");
    check(config.str().find(" lm_retirement=union ")!=std::string::npos &&
          config.str().find(" lm_retirement=dual ")==std::string::npos,"wrong union retirement echo");
    check(!aligned.options.nodeCg.earlySupply.restartAfterExact &&
          aligned.options.nodeCg.pricing.resourceCertifiedVisitDominance &&
          aligned.options.nodeCg.pricing.splitResource==BidirectionalSplitResource::Time,
          "mixed ablations enabled without evidence");
    const auto overridden=parse({"file.txt","--stage-seconds","25","--profile","baseline","--lp-seconds","4"});
    check(overridden.profile.options.timeLimitSeconds==25 && overridden.profile.options.nodeCg.timeLimitSeconds==25
          && overridden.profile.options.nodeCg.pricing.timeLimitSeconds==25 && overridden.profile.options.nodeCg.rmp.timeLimitSeconds==4,
          "named profile budget override is inconsistent");
}
void overrides() {
    const auto branch=parse({"file.txt","--branch-testing","bkf","--stage-seconds","9","--profile","aligned",
                             "--branching","arc-undirected-aggregate","--max-labels","35000"});
    const auto& testing=branch.profile.options.branchTesting;
    check(testing.lpCandidates==60&&testing.heuristicCandidates==3&&testing.exactCandidates==1&&
          testing.lpPopulation==100&&testing.heuristicPopulation==4&&
          testing.nodeSeconds==9&&testing.stageSeconds==9&&testing.maxLabels==35000,"aligned non-learning BKF policy");
    check(branch.profile.options.nodeCg.lpReuse.enabled,"aligned aggregate branch lost parent reuse");
    check(!parse({"file.txt","--profile","aligned","--branching","arc-undirected-aggregate",
                  "--branch-testing","bkf","--lp-reuse","off"}).profile.options.nodeCg.lpReuse.enabled,
          "explicitly disabled parent reuse was re-enabled");
    std::ostringstream probeEcho;
    writeEffectiveSolverProfile(probeEcho,branch.profile,"CPLEX");
    check(probeEcho.str().find(" branch_lp_population=100 branch_heuristic_population=4 ")!=std::string::npos,
          "effective BKF calibration missing");
    auto changed=branch.profile.options;
    changed.branchTesting.lpPopulation=90;
    check(solverOptionsId(branch.profile.options)!=solverOptionsId(changed),"BKF population missing from options ID");
    const auto fixed=parse({"file.txt","--branch-testing","fixed","--profile","aligned",
                            "--branching","arc-undirected-aggregate"}).profile.options.branchTesting;
    check(!fixed.lpPopulation&&!fixed.heuristicPopulation&&fixed.lpCandidates==30,"fixed inherited BKF calibration");
    const auto control=parse({"file.txt","--profile","aligned","--cut-schedule","legacy","--domain-updates","off"});
    check(!control.profile.options.nodeCg.cuts.routeoptSchedule && !control.profile.options.nodeCg.inPlaceDomainUpdates,"alignment controls lost");
    const auto a=parse({"--pricing","plain","file.txt","--profile","aligned","--stage-seconds","9",
        "--stabilization","on","--softbox","off","--resource-mode","full","--pool-mip","on","--safe-arcs","on","--branch-testing","history",
        "--lp-reuse","basis","--lm-memory","arc","--shrink-memory","on","--batch-size","7","--search-cutoff","42.1"});
    const auto& o=a.profile.options;
    check(o.nodeCg.pricing.backend==PricingBackend::PlainLabeling && o.nodeCg.stabilization.enabled
          && o.nodeCg.poolMip.enabled && o.nodeCg.pricing.safeArcs.enabled,"technology override lost");
    check(o.branchTesting.enabled && !o.branchTesting.useBkf && o.branchTesting.nodeSeconds==0,"history preset wrong");
    check(o.nodeCg.lpReuse.enabled && o.nodeCg.lpReuse.inheritBasis && !o.nodeCg.lpReuse.cloneParentModel
          && !o.nodeCg.lpReuse.cleanColumns,"basis preset wrong");
    check(o.nodeCg.cuts.lm.memoryMode==RouteOpt::Cuts::LmMemoryMode::Arc && o.nodeCg.cuts.lm.shrinkMemory,"memory override lost");
    check(o.searchCutoff && std::abs(*o.searchCutoff-42.1)<1e-12,"explicit cutoff lost");
    auto root=makeSolverProfile("baseline");applySolverOption(root,"root-cuts","on");
    applySolverOption(root,"join-bounds","on");
    applySolverOption(root,"heuristic-restart","on");
    check(root.options.nodeCg.earlySupply.restartAfterExact,"heuristic restart option lost");
    check(solverOptionFields(root.options).find("heuristic_restart=true")!=std::string::npos,"restart option not echoed");
    applySolverOption(root,"split-resource","capacity");
    check(root.options.nodeCg.pricing.splitResource==BidirectionalSplitResource::Capacity,"split resource lost");
    check(root.options.nodeCg.pricing.bidirectionalBucketBounds,"join bound option lost");
    check(solverOptionFields(root.options).find("join_bounds=true")!=std::string::npos,"join option not echoed");
    check(root.options.nodeCg.cuts.rootSchedule.enabled,"root schedule override lost");
    const auto visitId=solverOptionsId(root.options);
    const auto enumId=solverOptionsId(root.options);
    applySolverOption(root,"enumeration","on");
    check(root.options.enumeration.enabled && solverOptionsId(root.options)!=enumId &&
          solverOptionFields(root.options).find("enumeration=true")!=std::string::npos,"enumeration identity missing");
    applySolverOption(root,"enumeration","off");
    check(solverOptionsId(root.options)==enumId,"enumeration switch not reversible");
    applySolverOption(root,"ng-adaptive","on");
    check(root.options.nodeCg.ng.adaptive.enabled && solverOptionsId(root.options)!=enumId &&
          solverOptionFields(root.options).find("ng_adaptive=true")!=std::string::npos,"adaptive ng identity missing");
    applySolverOption(root,"ng-adaptive","off");
    check(solverOptionsId(root.options)==enumId,"adaptive ng switch not reversible");
    applySolverOption(root,"bidirectional-heuristics","on");
    check(root.options.nodeCg.pricing.bidirectionalHeuristics && solverOptionsId(root.options)!=enumId &&
          solverOptionFields(root.options).find("bidirectional_heuristics=true")!=std::string::npos,"bidirectional heuristic identity missing");
    applySolverOption(root,"bidirectional-heuristics","off");
    check(solverOptionsId(root.options)==enumId,"bidirectional heuristic switch not reversible");
    applySolverOption(root,"visit-dominance","on");
    check(root.options.nodeCg.pricing.resourceCertifiedVisitDominance &&
          solverOptionFields(root.options).find("visit_dominance=true")!=std::string::npos &&
          solverOptionsId(root.options)!=visitId,"visit dominance option not reflected in config identity");
    applySolverOption(root,"visit-dominance","off");
    check(solverOptionsId(root.options)==visitId,"visit dominance toggle not reversible");
    const auto separate=parse({"file.txt","--profile","baseline","--root-cuts","on",
        "--root-cut-rounds","6","--root-cut-updates","12","--root-cut-work","123456",
        "--root-lm-quota","48","--root-lm-states","8","--root-repricing-seconds","2.5",
        "--cut-rounds","2","--lm-quota","16"});
    const auto& cuts=separate.profile.options.nodeCg.cuts;
    check(cuts.rootSchedule.maxRounds==6 && cuts.rootSchedule.maxUpdatesPerRound==12
          && cuts.rootSchedule.maxWorkPerNode==123456 && cuts.rootSchedule.maxActiveLm==48
          && cuts.rootSchedule.maxLmStatesPerCustomer==8 && cuts.rootSchedule.maxRepricingSeconds==2.5,
          "root override missing");
    check(cuts.maxRounds==2 && cuts.lm.maxActiveCuts==16,"root override changed nonroot policy");
    const auto b=parse({"--lp-seconds","4","file.txt","--profile","baseline","--stage-seconds","25"});
    const auto c=parse({"--stage-seconds","25","--profile","baseline","file.txt","--lp-seconds","4"});
    check(solverOptionsId(b.profile.options)==solverOptionsId(c.profile.options),"option order changes semantics");
    const auto exactFirst=parse({"file.txt","--exact-batch-size","1000","--profile","baseline","--batch-size","7"});
    const auto exactLast=parse({"file.txt","--batch-size","7","--profile","baseline","--exact-batch-size","1000"});
    check(exactFirst.profile.options.nodeCg.pricing.maxNegativeRoutesPerStart==7 &&
          exactFirst.profile.options.nodeCg.exactMaxNegativeRoutesPerStart==1000,
          "EXACT override changed heuristic/common batch");
    check(solverOptionsId(exactFirst.profile.options)==solverOptionsId(exactLast.profile.options),
          "exact batch depends on argument order");
    auto direct=makeSolverProfile("baseline");
    applySolverOption(direct,"exact-batch-size","3");applySolverOption(direct,"batch-size","9");
    check(direct.options.nodeCg.exactMaxNegativeRoutesPerStart==3 && direct.options.nodeCg.pricing.maxNegativeRoutesPerStart==9,
          "later generic batch erased explicit EXACT override");
    const auto rf=parse({"file.txt","--profile","baseline","--branching","rf","--ng","off","--cuts","off","--pricing-direction","forward"});
    check(rf.profile.options.strategy==BranchStrategy::RyanFoster,"explicit RF fallback unavailable");
}
void rejections() {
    rejects({},"required");rejects({"file.txt"},"required");
    rejects({"file.txt","--profile","baseline","--profile","aligned"},"duplicate");
    rejects({"file.txt","--profile","fastest"},"legacy, baseline or aligned");
    rejects({"file.txt","--profile","aligned","--lm-scope","global-switch"},"shared or per-start");
    rejects({"file.txt","--profile","aligned","--mixed-r1c","on","--lm-scope","shared"},"requires --lm-scope per-start");
    rejects({"file.txt","--profile","aligned","--mixed-r1c","on","--cuts","rcc"},"requires --cuts lm or both");
    rejects({"file.txt","--profile","aligned","--mixed-r1c","on","--mixed-pairs","0"},"requires positive");
    rejects({"file.txt","--profile","aligned","--mixed-updates","1"},"enable with --mixed-r1c on");
    rejects({"file.txt","--profile","aligned","--mixed-r1c","on","--mixed-selection","compact"},"requires --mixed-r1c only");
    rejects({"file.txt","--profile","aligned","--mixed-selection","fast"},"must be compact");
    rejects({"file.txt","--profile","aligned","--initial-cuts","both"},"initial-cuts");
    rejects({"file.txt","--profile","aligned","--mixed-r1c","only","--cuts","both"},"requires --cuts lm");
    rejects({"file.txt","--profile","aligned","--mixed-r1c","only","--cuts","lm","--resource-mode","single"},"resource-mode full");
    rejects({"file.txt","--profile","baseline","--lm-scope","per-start"},"per-start requires");
    rejects({"file.txt","--profile","aligned","--lm-scope","per-start","--cut-schedule","legacy"},"per-start requires");
    rejects({"file.txt","--profile","aligned","--lm-retirement","full"},"dual or union");
    rejects({"file.txt","--profile","aligned","--lm-retirement","union"},"requires --lm-scope per-start");
    rejects({"file.txt","--profile","aligned","--lm-scope","per-start","--lm-retirement","union",
             "--cut-management","off"},"--cut-management on");
    rejects({"file.txt","--profile","aligned","--lm-scope","per-start","--lm-retirement","union",
             "--cuts","rcc"},"--cuts lm or both");
    rejects({"file.txt","--profile","baseline","--pricing"},"missing value");
    rejects({"file.txt","second.txt","--profile","baseline"},"exactly one");
    rejects({"file.txt","--profile","baseline","-u","12"},"unknown option");
    rejects({"file.txt","--profile","baseline","--set","anything=1"},"unknown option");
    rejects({"file.txt","--profile","baseline","--branching","rf"},"RF");
    rejects({"file.txt","--profile","baseline","--batch-size","0"},"positive");
    rejects({"file.txt","--profile","baseline","--exact-batch-size","0"},"positive");
    for(const auto value:{"-1","1.5","1x","184467440737095516160","inherit"})
        rejects({"file.txt","--profile","baseline","--exact-batch-size",value},"nonnegative integer");
    rejects({"file.txt","--profile","baseline","--exact-batch-size","2","--exact-batch-size","3"},"duplicate");
    rejects({"file.txt","--profile","baseline","--bucket-count","0"},"positive");
    rejects({"file.txt","--profile","baseline","--ng-size","0"},"positive");
    rejects({"file.txt","--profile","baseline","--ng","off","--ng-adaptive","on"},"requires --ng on");
    rejects({"file.txt","--profile","baseline","--pricing-direction","forward","--bidirectional-heuristics","on"},"requires bidirectional");
    rejects({"file.txt","--profile","aligned","--split-resource","capacity"},"single requires time");
    const auto cap=parse({"file.txt","--profile","aligned","--resource-mode","full","--split-resource","capacity"});
    check(cap.profile.options.nodeCg.pricing.bidirectionalHeuristics &&
          cap.profile.options.nodeCg.pricing.splitResource==BidirectionalSplitResource::Capacity,
          "capacity split disabled full-resource bidirectional supply");
    for(const auto value:{"-1","nan","inf","1x","1e999"," "})
        rejects({"file.txt","--profile","baseline","--stage-seconds",value},"finite nonnegative");
    for(const auto value:{"-1","1.5","1x","184467440737095516160"})
        rejects({"file.txt","--profile","baseline","--max-labels",value},"nonnegative integer");
    rejects({"file.txt","--profile","baseline","--stabilization","maybe"},"on or off");
    rejects({"file.txt","--profile","baseline","--heuristic-restart","maybe"},"on or off");
    rejects({"file.txt","--profile","baseline","--visit-dominance","maybe"},"on or off");
    rejects({"file.txt","--profile","baseline","--lp-reuse","all"},"off, basis or full");
    rejects({"file.txt","--profile","baseline","--search-cutoff","nan"},"finite nonnegative");
    rejects({"file.txt","--profile","baseline","--root-lm-quota","-2"},"nonnegative integer");
    rejects({"file.txt","--profile","baseline","--root-repricing-seconds","inf"},"finite nonnegative");
    rejects({"file.txt","--profile","baseline","--split-resource","other"},"time or capacity");
    rejects({"file.txt","--profile","baseline","--root-cuts","on","--root-cut-rounds","1"},"root schedule minimum");
}
struct Comma : std::numpunct<char> {char do_decimal_point() const override{return ',';}};
void echo() {
    auto p=makeSolverProfile("baseline");
    const auto id=solverOptionsId(p.options);
    check(id.size()==16,"options identity size");
    auto out=std::ostringstream{};out.imbue(std::locale(std::locale::classic(),new Comma));
    writeEffectiveSolverProfile(out,p,"CPLEX");
    const auto text=out.str();
    check(text.starts_with("CONFIG schema=1 profile=\"baseline\""),"missing config schema");
    for(const auto token:{"solver=\"CPLEX\"","search_cutoff=NA","ng=true","lm_active=16","manual_rcc_sets=[]","max_labels_per_start=4000000",
        "lm_retirement=dual","exact_batch=inherit","effective_exact_batch=16"})
        check(text.find(token)!=std::string::npos,"missing effective setting");
    check(text.find("meeting_fraction=0.5")!=std::string::npos,"locale changed effective values");
    p.options.nodeCg.cuts.lm.maxActiveCuts=32;
    check(solverOptionsId(p.options)!=id,"changed option has same identity");
    p.options.nodeCg.cuts.lm.maxActiveCuts=16;
    check(solverOptionsId(p.options)==id,"same options not deterministic");
    p.options.nodeCg.exactMaxNegativeRoutesPerStart=16;
    check(solverOptionsId(p.options)!=id,"explicit exact batch not represented in identity");
    check(solverOptionFields(p.options).find("exact_batch=16 effective_exact_batch=16")!=std::string::npos,
          "explicit/effective exact batch missing");
    p.options.nodeCg.exactMaxNegativeRoutesPerStart.reset();
    check(solverOptionsId(p.options)==id,"cleared exact override did not restore identity");
    auto run=std::ostringstream{};writeSolverRunLog(run,p.options);
    check(run.str().starts_with("RUN branching=arc pricing=bucket"),"legacy RUN prefix changed");
    out.str("");writeEffectiveSolverProfile(out,makeSolverProfile("aligned"),"GUROBI");
    check(out.str().starts_with("CONFIG schema=1 profile=\"aligned\" profile_revision=11 "),
          "wrong aligned profile revision");
    check(out.str().find("profile_status=candidate")!=std::string::npos,"candidate misrepresented as tuned");
    auto enabled=makeSolverProfile("aligned").options;
    check(solverOptionFields(enabled).find("enumeration_ng_completion=false")!=std::string::npos,
          "inactive enumeration advertised a completion table");
    enabled.enumeration.enabled=true;
    check(solverOptionFields(enabled).find("enumeration_ng_completion=true")!=std::string::npos,
          "active completion table missing from profile");
    enabled.nodeCg.ng.enabled=false;
    check(solverOptionFields(enabled).find("enumeration_ng_completion=false")!=std::string::npos,
          "ng-disabled enumeration advertised a completion table");
}
void metrics() {
    BpResult result;result.stageId=7;result.lpSeconds=10;result.seconds=20;result.nodesSolved=2;result.cgIterations=2;
    BpNodeRecord first;first.nodeLowerBound=5;first.lpObjective=6;first.seconds=4;first.action="split";
    first.cgStatus=RootCgStatus::LpConverged;
    first.cutStatistics.stopReason=CutStopReason::RoundLimit;
    CutRoundRecord round;round.boundBefore=4;round.boundAfter=5;round.updates=2;round.repricingSeconds=.5;
    round.family=RouteOpt::Cuts::CutFamily::LmSrc;round.averageRouteLength=8.5;round.separationMemory=RouteOpt::Cuts::LmMemoryMode::Arc;
    first.cutRounds.push_back(round);
    RootCgIteration a;a.rmpData.optimizeSeconds=.5;a.rmpData.readSeconds=.25;a.rmpData.verificationSeconds=.125;
    a.registrationSeconds=.5;a.snapshotSeconds=.25;a.heuristicRestartedAfterExact=true;
    a.pricingBatchSize=1000;first.iterations.push_back(a);
    result.nodes.push_back(first);result.nodes.push_back(first);
    result.nodes.back().iterations.front().pricingLevel=PricingLevel::Light;
    result.nodes.back().iterations.front().pricingBatchSize=16;
    auto& rootStep=result.nodes.front().iterations.front();
    rootStep.pricingStatistics.emplace();rootStep.phase=RmpPhase::Cost;rootStep.objective=8.;
    rootStep.bound.emplace();rootStep.bound->phase=RmpPhase::Cost;rootStep.bound->lowerBound=4.5;
    rootStep.integerImproved=true;rootStep.integerRouteCost=9.;
    rootStep.pricingWork=RootPricingWork::NgRecovery;
    rootStep.ngDecision="recovered";rootStep.ngReferenceSeconds=1.75;rootStep.ngPassSeconds=1.25;
    rootStep.ngPositiveRepeatedColumns=2;
    result.nodes.back().entryGlobalLowerBound=5.;result.nodes.back().entryUpperBound=9.;
    result.nodes.back().context.nodeId=2;
    result.nodes.back().parentId=0;result.nodes.back().incomingSide=false;
    auto& probe=result.branchProbes.emplace_back();result.nodes.front().probeIndex=0;
    probe.choices[0].count=3;
    probe.seedColumns=120;probe.keptSeedColumns=81;
    for(bool side:{false,true,false}) {
        auto& trial=probe.samples.emplace_back();
        trial.seconds=0.125;probe.seconds+=trial.seconds;
        trial.side=side;trial.completed=probe.samples.size()!=3;
    }
    result.nodes.back().enumerationStatus=EnumerationStatus::TimeLimit;
    result.nodes.back().completionLabels=31;result.nodes.back().reusedLabels=19;
    result.nodes.back().completionChecks=217;result.nodes.back().completionPrunes=12;
    result.nodes.back().enumerationStep="joins";
    result.nodes.back().routeEnumerationSeconds=.125;
    result.nodes.back().enumerationLabels=78;result.nodes.back().enumerationJoins=10;
    result.nodes.back().enumerationCandidates=4;result.nodes.back().enumerationThreshold=1.25;
    result.nodes.front().candidate=BranchCandidate{
        ArcDecision{{42,{ArcEndpointKind::Source,0},{ArcEndpointKind::Customer,40}},false},.25};
    result.nodes.back().upperChanges.push_back({.25,8.,"branch_probe"});
    result.searchCutoff=42;result.cutoffPrunedNodes=1;
    result.cutStatistics.unionChecks=9;result.cutStatistics.unionKept=4;
    result.pricingStatistics.certifiedVisitStarts=7;result.pricingStatistics.certifiedVisitBackwardGroups=3;
    result.pricingStatistics.visitComparisonsSkipped=90;result.pricingStatistics.forwardReverseVisitDominations=11;
    result.pricingStatistics.backwardReverseVisitDominations=4;
    std::ostringstream out;writeSolverMetrics(out,result);
    const auto text=out.str();
    for(const auto token:{"METRICS schema=1 stage=7","observations=2","lp_total_seconds=10","lp_optimize_seconds=1",
        "lp_read_seconds=0.5","lp_verify_seconds=0.25","registration_seconds=1","snapshot_seconds=0.5",
        "lp_detail_is_nested=true","first_incumbent_seconds=NA","root_lower_bound=5","cutoff_pruned_nodes=1","heuristic_restarts=2",
        "root_status=LpConverged","root_lp_closed=true","ROOT_CUT schema=1 stage=7","bound_before=4 bound_after=5",
        "ROOT_CUT_STOP schema=1 stage=7 reason=RoundLimit","certified_visit_starts=7","certified_visit_backward_groups=3",
        "mean_route_length=8.5 separation_memory=arc",
        "cut_union_checks=9 cut_union_kept=4",
        "visit_comparisons_skipped=90","forward_reverse_visit_dominations=11","backward_reverse_visit_dominations=4",
        "exact_batch_min=1000 exact_batch_max=1000","heuristic_batch_min=16 heuristic_batch_max=16"})
        check(text.find(token)!=std::string::npos,"incorrect metrics field");
    check(result.nodes.size()==2 && result.lpSeconds==10,"reporting mutated solver state");
    check(text.find("ROOT_PROGRESS schema=1 stage=7")!=std::string::npos &&
          text.find("lp=8 priced_lb=4.5 integer_proposal=9")!=std::string::npos &&
          text.find("priced_rcc=0 priced_lm=0 priced_arc_lm=0")!=std::string::npos &&
          text.find("ng_decision=recovered ng_pass_seconds=1.25 ng_reference_seconds=1.75 ng_repeated=2")!=std::string::npos &&
          text.find("BP_PROGRESS schema=1 stage=7 node=2 entry_lb=5 entry_ub=9")!=std::string::npos &&
          text.find("ROOT_WORK schema=1 stage=7 work=ng_recovery light=0 heavy=0 exact=1")!=std::string::npos &&
          text.find("UB_PROGRESS schema=1 stage=7 node=2 seconds=0.25 route_ub=8 source=branch_probe")!=std::string::npos &&
          text.find("parent=NA side=NA choice=42:S42-C40 flow=0.25")!=std::string::npos &&
          text.find("parent=0 side=minus")!=std::string::npos &&
          text.find("probe_lp=3/3/1 probe_heur=0/0/0 probe_exact=0/0/0")!=std::string::npos &&
          text.find("probe_side_seconds=0.375/0/0")!=std::string::npos &&
          text.find("seed_before=120 seed_after=81")!=std::string::npos &&
          text.find("support_labels=31 support_reused=19 support_checks=217 support_prunes=12 support_step=joins")!=std::string::npos &&
          text.find("enum_search_seconds=0.125 enum_final_seconds=0 enum_solver_seconds=0 enum_recovered_rows=0")!=std::string::npos &&
          text.find("enum_status=TimeLimit enum_threshold=1.25 enum_labels=78 enum_joins=10 enum_candidates=4 enum_routes=0")!=std::string::npos &&
          text.find("ub_updates=1")!=std::string::npos &&
          text.find("light=0 heavy=0 exact=1")!=std::string::npos,
          "missing progress or conflated restricted LP with certified bound");
    rootStep.bound->phase=rootStep.phase=RmpPhase::Feasibility;
    rootStep.integerImproved=false;rootStep.integerRouteCost.reset();
    result.nodes.front().cgStatus=RootCgStatus::TimeLimit;out.str("");writeSolverMetrics(out,result);
    check(out.str().find("root_status=TimeLimit root_lp_closed=false")!=std::string::npos,"unclosed root reported as closed");
    check(out.str().find("lp=8 priced_lb=NA integer_proposal=NA")!=std::string::npos,"Phase-I was priced as distance");
    RootCgIteration step;
    step.phase=RmpPhase::Cost;step.pricingStatistics.emplace();
    step.pricingLevel=PricingLevel::Light;step.addedColumns=30;
    auto& steps=result.nodes.front().iterations;
    steps.clear();
    for(std::size_t i=1;i<=32;++i) {
        step.iteration=i;step.columnsBefore=100+30*(i-1);step.columnsAfter=step.columnsBefore+30;
        steps.push_back(step);
    }
    step.pricingLevel=PricingLevel::Heavy;step.iteration=33;step.columnsBefore=1060;step.columnsAfter=1090;
    steps.push_back(step);
    out.str("");writeSolverMetrics(out,result);
    check(out.str().find("level_calls=30 real_before=970 ")!=std::string::npos &&
          out.str().find("level_calls=31 real_before=1000 ")!=std::string::npos &&
          out.str().find("level_calls=32 ")==std::string::npos &&
          out.str().find("level_calls=1 real_before=1060 ")!=std::string::npos,
          "progress lost the before/after boundary or miscounted a level change");
}
}
int main(int argc,char** argv) {
    try {
        check(argc==2,"case required");const std::string name=argv[1];
        if(name=="defaults")defaults();else if(name=="baseline")baseline();else if(name=="overrides")overrides();
        else if(name=="rejections")rejections();else if(name=="echo")echo();else if(name=="metrics")metrics();
        else throw std::runtime_error("unknown case");
        std::cout<<"PASS "<<name<<'\n';return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
