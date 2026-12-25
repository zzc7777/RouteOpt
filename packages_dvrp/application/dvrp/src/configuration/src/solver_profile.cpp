/* RouteOpt DVRP, GPL-3.0. See solver_profile.hpp for configuration boundaries. */
#include "solver_profile.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
namespace {
std::ostringstream stream() {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    return out;
}
[[noreturn]] void invalid(std::string_view key, std::string_view why) {
    throw std::invalid_argument("--" + std::string(key) + " " + std::string(why));
}
double number(std::string_view key, std::string_view text) {
    double value{};
    const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
    if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size() || !std::isfinite(value) || value<0)
        invalid(key,"must be a finite nonnegative number");
    return value;
}
std::size_t count(std::string_view key, std::string_view text) {
    std::size_t value{};
    const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
    if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size())
        invalid(key,"must be a nonnegative integer in size_t range");
    return value;
}
bool flag(std::string_view key, std::string_view text) {
    if(text=="on")return true;
    if(text=="off")return false;
    invalid(key,"must be on or off");
}
const char* branchName(BranchStrategy strategy) {
    switch(strategy) {
        case BranchStrategy::RyanFoster:return "rf";
        case BranchStrategy::StartDirectedArc:return "arc";
        case BranchStrategy::StartUndirectedEdge:return "arc-undirected";
        case BranchStrategy::AggregatedDirectedArc:return "arc-aggregate";
        case BranchStrategy::AggregatedUndirectedEdge:return "arc-undirected-aggregate";
        default:return "invalid";
    }
}
const char* pricingName(PricingBackend backend) {
    switch(backend) {
        case PricingBackend::PlainLabeling:return "plain";
        case PricingBackend::BucketGraph:return "bucket";
        default:return "invalid";
    }
}
const char* truth(bool value) {return value?"true":"false";}
bool allowed(std::string_view key) {
    static constexpr std::string_view keys[]{
        "branching","pricing","pricing-direction","stage-seconds","max-nodes",
        "max-labels","batch-size","exact-batch-size","bucket-count","ng","ng-size","cuts","cut-scope",
        "cut-rounds","cut-work","cut-updates","lm-quota","cut-management","cut-schedule","domain-updates",
        "stabilization","softbox","resource-mode","column-lifecycle","pool-mip","safe-arcs","branch-testing","lp-reuse","enumeration","ng-adaptive","bidirectional-heuristics",
        "lm-scope","lm-retirement","lm-memory","shrink-memory","early-supply","early-batch","heuristic-pricing","heuristic-restart",
        "initial-cuts","mixed-r1c","mixed-pairs","mixed-width","mixed-updates","mixed-selection",
        "inherit-routes","cache-buckets","share-backward","backward-cache","join-bounds","visit-dominance","split-resource","node-seconds","lp-seconds","pricing-seconds","search-cutoff","root-cuts",
        "root-cut-rounds","root-cut-updates","root-cut-work","root-lm-quota","root-lm-states","root-repricing-seconds"};
    return std::find(std::begin(keys),std::end(keys),key)!=std::end(keys);
}
std::string optionalNumber(const std::optional<double>& value) {
    if(!value)return "NA";
    auto out=stream();out<<*value;return out.str();
}
const char* rootStatusName(const std::optional<RootCgStatus>& status) {
    if(!status)return "NotSolved";
    switch(*status) {
        case RootCgStatus::LpConverged:return "LpConverged";
        case RootCgStatus::IntegerGapClosed:return "IntegerGapClosed";
        case RootCgStatus::LpInfeasible:return "LpInfeasible";
        case RootCgStatus::TimeLimit:return "TimeLimit";
        case RootCgStatus::ResourceLimit:return "ResourceLimit";
        case RootCgStatus::IterationLimit:return "IterationLimit";
        case RootCgStatus::NumericalUnresolved:return "NumericalUnresolved";
        case RootCgStatus::HeuristicProbeFinished:return "HeuristicProbeFinished";
        default:return "Error";
    }
}
const char* cutStopName(CutStopReason reason) {
    switch(reason) {
        case CutStopReason::None:return "None";
        case CutStopReason::RoundLimit:return "RoundLimit";
        case CutStopReason::WorkLimit:return "WorkLimit";
        case CutStopReason::UpdatesDisabled:return "UpdatesDisabled";
        case CutStopReason::BoundTailOff:return "BoundTailOff";
        case CutStopReason::RepricingCost:return "RepricingCost";
        case CutStopReason::NoUsableCandidate:return "NoUsableCandidate";
        case CutStopReason::IntegerGapClosed:return "IntegerGapClosed";
        case CutStopReason::CutRoundRollback:return "CutRoundRollback";
        case CutStopReason::IncompleteSeparation:return "IncompleteSeparation";
        default:return "Unknown";
    }
}
}

SolverProfile makeSolverProfile(std::string_view name) {
    SolverProfile profile;profile.name=name;
    if(name=="legacy")return profile;
    if(name!="baseline" && name!="aligned")
        invalid("profile","must be legacy, baseline or aligned");
    auto& o=profile.options;
    o.strategy=BranchStrategy::StartDirectedArc;
    o.nodeCg.pricing.backend=PricingBackend::BucketGraph;
    o.nodeCg.pricing.direction=PricingDirection::Bidirectional;
    o.timeLimitSeconds=o.nodeCg.timeLimitSeconds=o.nodeCg.rmp.timeLimitSeconds=o.nodeCg.pricing.timeLimitSeconds=300;
    o.nodeCg.pricing.maxLabels=4000000;
    o.nodeCg.ng.enabled=true;
    o.nodeCg.cuts.mode=CutMode::Both;
    o.nodeCg.cuts.scope=CutScope::EveryNode;
    o.nodeCg.pricing.maxNegativeRoutesPerStart=16;
    o.nodeCg.pricing.shareBackwardLabels=true;
    o.nodeCg.pricing.meetingFraction=.5;
    o.nodeCg.ng.initialSize=8;
    o.nodeCg.useHeuristicPricing=true;
    o.nodeCg.earlySupply.enabled=true;
    o.nodeCg.earlySupply.stopAfterBatch=false;
    o.nodeCg.earlySupply.maxProductiveSoftLimitRoundsPerLevel=32;
    o.nodeCg.cuts.management.enabled=true;
    o.nodeCg.cuts.lm.maxActiveCuts=16;
    o.nodeCg.cuts.lm.memoryMode=Cuts::LmMemoryMode::Node;
    o.nodeCg.cuts.lm.shrinkMemory=false;
    o.nodeCg.cuts.rootSchedule.enabled=false;
    o.nodeCg.stabilization.enabled=false;
    o.nodeCg.poolMip.enabled=false;
    o.nodeCg.pricing.safeArcs.enabled=false;
    o.branchTesting.enabled=false;
    o.nodeCg.lpReuse.enabled=false;
    // One global measured candidate, never selected by instance name. Keep the
    // legacy/baseline defaults frozen; mixed/negative ablations remain opt-in.
    if(name=="aligned") {
        o.nodeCg.cuts.rootSchedule.enabled=false;
        o.nodeCg.cuts.routeoptSchedule=true;
        o.nodeCg.pricing.bidirectionalBucketBounds=true;
        o.nodeCg.routeoptSchedule=true;o.nodeCg.softBox=true;
        o.enumeration.ngCompletion=true;
        o.nodeCg.routeoptColumnLifecycle=true;
        o.nodeCg.rmp.relaxCapacity=true;
        o.nodeCg.pricing.routeoptSupply=true;o.nodeCg.pricing.frontierJoins=true;
        o.nodeCg.pricing.bidirectionalHeuristics=true;
        o.nodeCg.pricing.resourceCertifiedVisitDominance=true;
        o.nodeCg.pricing.maxNegativeRoutesPerStart=30;
        o.nodeCg.exactMaxNegativeRoutesPerStart=1000;
        o.nodeCg.lightMaxLabels=o.nodeCg.heavyMaxLabels=o.nodeCg.pricing.maxLabels;
        o.nodeCg.lightTimeLimitSeconds=o.nodeCg.heavyTimeLimitSeconds=1e30;
    }
    return profile;
}

void applySolverOption(SolverProfile& profile,std::string_view key,std::string_view value) {
    auto& o=profile.options;auto& cg=o.nodeCg;auto& p=cg.pricing;
    if(key=="softbox"){cg.softBox=flag(key,value);return;}
    if(key=="column-lifecycle"){cg.routeoptColumnLifecycle=flag(key,value);return;}
    if(key=="resource-mode") {
        if(value=="single")cg.rmp.relaxCapacity=true;
        else if(value=="full")cg.rmp.relaxCapacity=false;
        else invalid(key,"must be single or full");
        return;
    }
    if(key=="cut-schedule") {
        if(value=="routeopt")cg.cuts.routeoptSchedule=true;
        else if(value=="legacy")cg.cuts.routeoptSchedule=false;
        else invalid(key,"must be routeopt or legacy");
        return;
    }
    if(key=="domain-updates"){cg.inPlaceDomainUpdates=flag(key,value);return;}
    if(!allowed(key))throw std::invalid_argument("unknown option: --"+std::string(key));
    if(key=="branching") {
        if(value=="rf")o.strategy=BranchStrategy::RyanFoster;
        else if(value=="arc")o.strategy=BranchStrategy::StartDirectedArc;
        else if(value=="arc-undirected")o.strategy=BranchStrategy::StartUndirectedEdge;
        else if(value=="arc-aggregate")o.strategy=BranchStrategy::AggregatedDirectedArc;
        else if(value=="arc-undirected-aggregate")o.strategy=BranchStrategy::AggregatedUndirectedEdge;
        else invalid(key,"must be rf or arc, arc-undirected, arc-aggregate, arc-undirected-aggregate");
    } else if(key=="pricing") {
        if(value=="plain")p.backend=PricingBackend::PlainLabeling;
        else if(value=="bucket")p.backend=PricingBackend::BucketGraph;
        else invalid(key,"must be plain or bucket");
    } else if(key=="pricing-direction") {
        if(value=="forward")p.direction=PricingDirection::Forward;
        else if(value=="bidirectional")p.direction=PricingDirection::Bidirectional;
        else invalid(key,"must be forward or bidirectional");
    } else if(key=="stage-seconds") {
        o.timeLimitSeconds=number(key,value);
        if(profile.name!="legacy")cg.timeLimitSeconds=cg.rmp.timeLimitSeconds=p.timeLimitSeconds=o.timeLimitSeconds;
    } else if(key=="node-seconds")cg.timeLimitSeconds=number(key,value);
    else if(key=="search-cutoff")o.searchCutoff=number(key,value);
    else if(key=="lp-seconds")cg.rmp.timeLimitSeconds=number(key,value);
    else if(key=="pricing-seconds")p.timeLimitSeconds=number(key,value);
    else if(key=="max-nodes")o.maxNodes=count(key,value);
    else if(key=="max-labels")p.maxLabels=count(key,value);
    else if(key=="batch-size")p.maxNegativeRoutesPerStart=count(key,value);
    else if(key=="exact-batch-size")cg.exactMaxNegativeRoutesPerStart=count(key,value);
    else if(key=="bucket-count")p.bucketCount=count(key,value);
    else if(key=="ng")cg.ng.enabled=flag(key,value);
    else if(key=="ng-adaptive")cg.ng.adaptive.enabled=flag(key,value);
    else if(key=="bidirectional-heuristics")p.bidirectionalHeuristics=flag(key,value);
    else if(key=="ng-size")cg.ng.initialSize=count(key,value);
    else if(key=="cuts") {
        if(value=="off")cg.cuts.mode=CutMode::Off;
        else if(value=="rcc")cg.cuts.mode=CutMode::Rcc;
        else if(value=="lm")cg.cuts.mode=CutMode::LmSrc;
        else if(value=="both")cg.cuts.mode=CutMode::Both;
        else invalid(key,"must be off, rcc, lm or both");
    } else if(key=="cut-scope") {
        if(value=="root")cg.cuts.scope=CutScope::RootOnly;
        else if(value=="tree")cg.cuts.scope=CutScope::EveryNode;
        else invalid(key,"must be root or tree");
    } else if(key=="cut-rounds")cg.cuts.maxRounds=count(key,value);
    else if(key=="cut-work")cg.cuts.maxWorkPerNode=count(key,value);
    else if(key=="cut-updates")cg.cuts.maxUpdatesPerRound=count(key,value);
    else if(key=="lm-quota")cg.cuts.lm.maxActiveCuts=count(key,value);
    else if(key=="cut-management")cg.cuts.management.enabled=flag(key,value);
    else if(key=="root-cuts")cg.cuts.rootSchedule.enabled=flag(key,value);
    else if(key=="root-cut-rounds")cg.cuts.rootSchedule.maxRounds=count(key,value);
    else if(key=="root-cut-updates")cg.cuts.rootSchedule.maxUpdatesPerRound=count(key,value);
    else if(key=="root-cut-work")cg.cuts.rootSchedule.maxWorkPerNode=count(key,value);
    else if(key=="root-lm-quota")cg.cuts.rootSchedule.maxActiveLm=count(key,value);
    else if(key=="root-lm-states")cg.cuts.rootSchedule.maxLmStatesPerCustomer=count(key,value);
    else if(key=="root-repricing-seconds")cg.cuts.rootSchedule.maxRepricingSeconds=number(key,value);
    else if(key=="stabilization")cg.stabilization.enabled=flag(key,value);
    else if(key=="pool-mip")cg.poolMip.enabled=flag(key,value);
    else if(key=="enumeration")o.enumeration.enabled=flag(key,value);
    else if(key=="safe-arcs")p.safeArcs.enabled=flag(key,value);
    else if(key=="branch-testing") {
        if(value!="off" && value!="history" && value!="fixed" && value!="bkf")invalid(key,"must be off, history, fixed or bkf");
        o.branchTesting=BranchTestingOptions{};
        o.branchTesting.enabled=value!="off";
        o.branchTesting.useBkf=value=="bkf";
        if(value=="history")o.branchTesting.nodeSeconds=o.branchTesting.stageSeconds=0;
    } else if(key=="lp-reuse") {
        if(value!="off" && value!="basis" && value!="full")invalid(key,"must be off, basis or full");
        cg.lpReuse=LpReuseOptions{};
        cg.lpReuse.enabled=value!="off";
        if(value=="basis")cg.lpReuse.cloneParentModel=cg.lpReuse.cleanColumns=false;
    } else if(key=="lm-scope") {
        if(value=="shared")cg.cuts.lm.perStart=false;
        else if(value=="per-start")cg.cuts.lm.perStart=true;
        else invalid(key,"must be shared or per-start");
    } else if(key=="lm-retirement") {
        if(value=="dual")cg.cuts.management.recheckLmUnion=false;
        else if(value=="union")cg.cuts.management.recheckLmUnion=true;
        else invalid(key,"must be dual or union");
    } else if(key=="lm-memory") {
        if(value=="node")cg.cuts.lm.memoryMode=Cuts::LmMemoryMode::Node;
        else if(value=="arc")cg.cuts.lm.memoryMode=Cuts::LmMemoryMode::Arc;
        else invalid(key,"must be node or arc");
    } else if(key=="shrink-memory")cg.cuts.lm.shrinkMemory=flag(key,value);
    else if(key=="initial-cuts") {
        if(value!="lm")invalid(key,"must be lm");
        profile.initialLm=true;
    } else if(key=="mixed-r1c") {
        if(value!="on" && value!="off" && value!="only")invalid(key,"must be on, off or only");
        cg.cuts.lm.mixedR1c=value!="off";
        cg.cuts.lm.mixedOnly=value=="only";
    } else if(key=="mixed-selection") {
        if(value!="compact")invalid(key,"must be compact");
        cg.cuts.lm.mixedCompact=true;
    }
    else if(key=="mixed-pairs")cg.cuts.lm.mixedPairsPerStart=count(key,value);
    else if(key=="mixed-width")cg.cuts.lm.mixedBeamWidth=count(key,value);
    else if(key=="mixed-updates")cg.cuts.lm.mixedMaxUpdates=count(key,value);
    else if(key=="early-supply")cg.earlySupply.enabled=flag(key,value);
    else if(key=="early-batch")cg.earlySupply.stopAfterBatch=flag(key,value);
    else if(key=="heuristic-restart")cg.earlySupply.restartAfterExact=flag(key,value);
    else if(key=="heuristic-pricing")cg.useHeuristicPricing=flag(key,value);
    else if(key=="inherit-routes")o.inheritParentRoutes=flag(key,value);
    else if(key=="cache-buckets")p.cacheBucketGraph=flag(key,value);
    else if(key=="share-backward")p.shareBackwardLabels=flag(key,value);
    else if(key=="backward-cache")p.backwardCacheBytes=flag(key,value)?PricingOptions::backwardCacheLimit:0;
    else if(key=="join-bounds")p.bidirectionalBucketBounds=flag(key,value);
    else if(key=="visit-dominance")p.resourceCertifiedVisitDominance=flag(key,value);
    else if(key=="split-resource") {
        if(value=="time")p.splitResource=BidirectionalSplitResource::Time;
        else if(value=="capacity")p.splitResource=BidirectionalSplitResource::Capacity;
        else invalid(key,"must be time or capacity");
    }
}

void validateSolverProfile(const SolverProfile& profile) {
    const auto& o=profile.options;const auto& cg=o.nodeCg;const auto& p=cg.pricing;
    if(profile.name!="legacy" && profile.name!="baseline" && profile.name!="aligned")invalid("profile","is unknown");
    if(std::string_view(branchName(o.strategy))=="invalid")invalid("branching","is required");
    if(std::string_view(pricingName(p.backend))=="invalid")invalid("pricing","must be plain or bucket");
    if(p.direction!=PricingDirection::Forward && p.direction!=PricingDirection::Bidirectional)
        invalid("pricing-direction","must be forward or bidirectional");
    if(cg.cuts.lm.perStart && (!cg.routeoptSchedule || !cg.cuts.routeoptSchedule ||
       p.direction!=PricingDirection::Bidirectional || p.backend!=PricingBackend::BucketGraph))
        invalid("lm-scope","per-start requires aligned, RouteOpt cut scheduling and bidirectional bucket pricing");
    if(profile.initialLm && (o.strategy==BranchStrategy::RyanFoster ||
       (cg.cuts.mode!=CutMode::Off && cg.cuts.mode!=CutMode::LmSrc)))
        invalid("initial-cuts","requires arc branching and --cuts off or lm");
    if(cg.cuts.lm.mixedCompact && !cg.cuts.lm.mixedOnly)
        invalid("mixed-selection","requires --mixed-r1c only");
    if(cg.cuts.lm.mixedOnly) {
        if(!cg.cuts.lm.mixedR1c || cg.cuts.mode!=CutMode::LmSrc)
            invalid("mixed-r1c","only requires --cuts lm");
        if(cg.rmp.relaxCapacity)invalid("mixed-r1c","only requires --resource-mode full to avoid lazy RCC");
    }
    if(cg.cuts.lm.mixedR1c) {
        if(!cg.cuts.lm.perStart)invalid("mixed-r1c","requires --lm-scope per-start");
        if(cg.cuts.mode!=CutMode::LmSrc && cg.cuts.mode!=CutMode::Both)
            invalid("mixed-r1c","requires --cuts lm or both");
        if(!cg.cuts.lm.mixedPairsPerStart || !cg.cuts.lm.mixedBeamWidth || !cg.cuts.lm.mixedMaxUpdates)
            invalid("mixed-r1c","requires positive mixed-pairs, mixed-width and mixed-updates");
    }
    if(p.backwardCacheBytes) {
        if(!cg.cuts.lm.perStart)invalid("backward-cache","requires --lm-scope per-start");
        if(!p.shareBackwardLabels)invalid("backward-cache","requires --share-backward on");
        if(p.splitResource!=BidirectionalSplitResource::Time)invalid("backward-cache","requires time split");
        if(p.safeArcs.enabled)invalid("backward-cache","requires --safe-arcs off");
        if(cg.cuts.mode!=CutMode::LmSrc && cg.cuts.mode!=CutMode::Both)invalid("backward-cache","requires --cuts lm or both");
    }
    if(cg.cuts.management.recheckLmUnion) {
        if(!cg.cuts.lm.perStart)invalid("lm-retirement","union requires --lm-scope per-start");
        if(!cg.cuts.management.enabled)invalid("lm-retirement","union requires --cut-management on");
        if(cg.cuts.mode!=CutMode::LmSrc && cg.cuts.mode!=CutMode::Both)
            invalid("lm-retirement","union requires --cuts lm or both");
    }
    for(double t:{o.timeLimitSeconds,cg.timeLimitSeconds,cg.rmp.timeLimitSeconds,p.timeLimitSeconds})
        if(!std::isfinite(t) || t<0)invalid("stage-seconds","and component times must be finite nonnegative numbers");
    if(o.searchCutoff && (!std::isfinite(*o.searchCutoff) || *o.searchCutoff<0))
        invalid("search-cutoff","must be a finite nonnegative number");
    if(!p.maxNegativeRoutesPerStart)invalid("batch-size","must be positive");
    if(cg.exactMaxNegativeRoutesPerStart && !*cg.exactMaxNegativeRoutesPerStart)
        invalid("exact-batch-size","must be positive");
    if(!p.bucketCount)invalid("bucket-count","must be positive");
    if(!cg.ng.initialSize)invalid("ng-size","must be positive");
    if(cg.ng.adaptive.enabled && !cg.ng.enabled)invalid("ng-adaptive","requires --ng on");
    if(p.bidirectionalHeuristics && (p.direction!=PricingDirection::Bidirectional ||
       o.strategy==BranchStrategy::RyanFoster))
        invalid("bidirectional-heuristics","requires bidirectional pricing and an arc strategy");
    if(cg.rmp.relaxCapacity && (p.splitResource!=BidirectionalSplitResource::Time ||
       o.strategy==BranchStrategy::RyanFoster || p.safeArcs.enabled))
        invalid("resource-mode","single requires time splitting without RF or safe-arcs; use full for those controls");
    if(cg.cuts.mode!=CutMode::Off && cg.cuts.mode!=CutMode::Rcc && cg.cuts.mode!=CutMode::LmSrc && cg.cuts.mode!=CutMode::Both)
        invalid("cuts","has an invalid value");
    if(cg.cuts.scope!=CutScope::RootOnly && cg.cuts.scope!=CutScope::EveryNode)invalid("cut-scope","has an invalid value");
    if(cg.cuts.rootSchedule.enabled && cg.cuts.rootSchedule.maxRounds<cg.cuts.rootSchedule.minimumRounds)
        invalid("root-cut-rounds","must be at least the root schedule minimum (2 by default); use --root-cuts off to disable");
    if(o.strategy==BranchStrategy::RyanFoster) {
        if(p.direction==PricingDirection::Bidirectional)throw std::invalid_argument("RF + bidirectional pricing is not supported");
        if(cg.ng.enabled)throw std::invalid_argument("RF + ng-route is not supported");
        if(cg.cuts.mode!=CutMode::Off)throw std::invalid_argument("RF + cuts is not supported");
    }
}

SolverArguments parseSolverArguments(std::span<const std::string_view> arguments) {
    std::map<std::string,std::string,std::less<>> values;
    std::string file;
    for(std::size_t i=0;i<arguments.size();++i) {
        const auto arg=arguments[i];
        if(!arg.empty() && arg.front()!='-') {
            if(!file.empty())throw std::invalid_argument("exactly one input file is required");
            file=arg;continue;
        }
        if(!arg.starts_with("--") || (arg!="--profile" && !allowed(arg.substr(2))))
            throw std::invalid_argument("unknown option: "+std::string(arg));
        const std::string key(arg.substr(2));
        if(values.contains(key))throw std::invalid_argument("duplicate option: "+std::string(arg));
        if(++i==arguments.size())throw std::invalid_argument("missing value for "+std::string(arg));
        values.emplace(key,arguments[i]);
    }
    SolverArguments parsed;parsed.file=std::move(file);
    parsed.profile=makeSolverProfile(values.contains("profile")?values.at("profile"):"legacy");
    if(parsed.file.empty() || (parsed.profile.name=="legacy" && (!values.contains("branching") || !values.contains("pricing"))))
        throw std::invalid_argument("file, --branching and --pricing are required unless a named baseline/aligned profile is selected");
    // Stage budget expands the named preset first; explicit component limits win
    // irrespective of command-line order. Legacy --stage-seconds remains stage-only.
    if(values.contains("stage-seconds"))applySolverOption(parsed.profile,"stage-seconds",values.at("stage-seconds"));
    for(const auto& [key,value]:values)if(key!="profile" && key!="stage-seconds")applySolverOption(parsed.profile,key,value);
    auto& o=parsed.profile.options;
    if(o.nodeCg.cuts.lm.mixedR1c && !values.contains("lm-scope"))o.nodeCg.cuts.lm.perStart=true;
    if(!o.nodeCg.cuts.lm.mixedR1c && (values.contains("mixed-pairs") || values.contains("mixed-width") ||
       values.contains("mixed-updates")))invalid("mixed-r1c","enable with --mixed-r1c on or only before tuning mixed options");
    if(parsed.profile.name=="aligned" && o.strategy==BranchStrategy::AggregatedUndirectedEdge &&
       o.nodeCg.ng.enabled && values.contains("branch-testing") &&
       (values.at("branch-testing")=="fixed"||values.at("branch-testing")=="bkf")) {
        // Non-learning RouteOpt: the first BKF request uses N, subsequent
        // estimates use M. One winner, no separate exact playoff.
        if(!values.contains("lp-reuse")) {
            o.nodeCg.lpReuse.enabled=true;
            o.nodeCg.lpReuse.dualSimplex=o.nodeCg.rmp.dualSimplex;
        }
        auto& t=o.branchTesting;
        t.lpCandidates=t.useBkf?60:30;t.heuristicCandidates=3;t.exactCandidates=1;
        if(t.useBkf) {t.lpPopulation=100;t.heuristicPopulation=4;}
        // No independent 0.1/0.25 s cap cutting off otherwise productive
        // tests. Formal LP, stage, and label/iteration limits still apply.
        t.nodeSeconds=t.stageSeconds=o.timeLimitSeconds;
        t.lpSeconds=o.nodeCg.rmp.timeLimitSeconds;t.heuristicSeconds=o.nodeCg.timeLimitSeconds;
        t.maxHeuristicIterations=std::max<std::size_t>(1,o.nodeCg.maxIterations);
        t.maxLabels=std::max<std::size_t>(1,o.nodeCg.pricing.maxLabels);
    }
    validateSolverProfile(parsed.profile);
    return parsed;
}

std::string solverOptionFields(const BpOptions& o) {
    const auto& c=o.nodeCg;const auto& p=c.pricing;auto out=stream();
    out << "branching=" << branchName(o.strategy) << " pricing=" << pricingName(p.backend)
        << " stage_seconds=" << o.timeLimitSeconds << " max_nodes=" << o.maxNodes
        << " search_cutoff=" << optionalNumber(o.searchCutoff)
        << " enumeration=" << truth(o.enumeration.enabled) << " enumeration_seconds=" << o.enumeration.timeLimitSeconds
        << " enumeration_labels=" << o.enumeration.maxLabels << " enumeration_routes=" << o.enumeration.maxRoutes
        << " enumeration_relative_gap=" << o.enumeration.maxRelativeGap
        << " enumeration_ng_completion=" << truth(o.enumeration.enabled && o.enumeration.ngCompletion && c.ng.enabled)
        << " node_seconds=" << c.timeLimitSeconds << " lp_seconds=" << c.rmp.timeLimitSeconds
        << " pricing_seconds=" << p.timeLimitSeconds << " max_iterations=" << c.maxIterations
        << " max_labels_per_start=" << p.maxLabels << " bucket_count=" << p.bucketCount
        << " max_graph_nodes=" << p.maxGraphNodes << " max_graph_arcs=" << p.maxGraphArcs
        << " abs_gap_tolerance=" << c.absoluteGapTolerance << " rel_gap_tolerance=" << c.relativeGapTolerance
        << " initial_routes=" << truth(c.addInitialRoutes) << " heuristic_pricing=" << truth(c.useHeuristicPricing)
        << " bidirectional_heuristics=" << truth(p.bidirectionalHeuristics)
        << " early_supply=" << truth(c.earlySupply.enabled) << " dual_stabilization=" << truth(c.stabilization.enabled)
        << " routeopt_schedule=" << truth(c.routeoptSchedule) << " softbox=" << truth(c.softBox)
        << " column_lifecycle=" << truth(c.routeoptColumnLifecycle)
        << " resource_mode=" << (c.rmp.relaxCapacity?"single":"full")
        << " routeopt_supply=" << truth(p.routeoptSupply) << " frontier_joins=" << truth(p.frontierJoins)
        << " stabilization_weight=" << c.stabilization.centerWeight << " stabilization_max_rounds=" << c.stabilization.maxConsecutiveRounds
        << " pool_mip=" << truth(c.poolMip.enabled) << " lp_reuse=" << c.lpReuse.enabled
        << " lp_clone=" << c.lpReuse.cloneParentModel << " lp_basis=" << c.lpReuse.inheritBasis
        << " lp_cleanup=" << c.lpReuse.cleanColumns << " lp_dual_simplex=" << c.lpReuse.dualSimplex
        << " safe_arcs=" << truth(p.safeArcs.enabled) << " jump_arcs=" << truth(p.safeArcs.jumpArcs)
        << " safe_arc_work_limit=" << p.safeArcs.maxWork
        << " pool_call_seconds=" << c.poolMip.timeLimitSeconds << " pool_stage_seconds=" << c.poolMip.maxSecondsPerStage
        << " pool_stage_calls=" << c.poolMip.maxCallsPerStage << " pool_node_calls=" << c.poolMip.maxCallsPerNode
        << " pool_lp_interval=" << c.poolMip.minLpInterval << " pool_new_columns=" << c.poolMip.minNewColumns
        << " pool_max_columns=" << c.poolMip.maxColumns << " pool_max_nonzeros=" << c.poolMip.maxNonzeros
        << " early_batch=" << truth(c.earlySupply.stopAfterBatch)
        << " heuristic_restart=" << truth(c.earlySupply.restartAfterExact)
        << " heuristic_productive_soft_limit_rounds=" << c.earlySupply.maxProductiveSoftLimitRoundsPerLevel
        << " light_seconds=" << c.lightTimeLimitSeconds << " heavy_seconds=" << c.heavyTimeLimitSeconds
        << " light_labels=" << c.lightMaxLabels << " heavy_labels=" << c.heavyMaxLabels
        << " cut_mode=" << static_cast<int>(c.cuts.mode) << " cut_scope=" << static_cast<int>(c.cuts.scope)
        << " pricing_direction=" << (p.direction==PricingDirection::Bidirectional?"bidirectional":"forward")
        << " pricing_level=" << static_cast<int>(p.level) << " share_backward=" << truth(p.shareBackwardLabels)
        << " join_bounds=" << truth(p.bidirectionalBucketBounds)
        << " visit_dominance=" << truth(p.resourceCertifiedVisitDominance)
        << " split_resource=" << (p.splitResource==BidirectionalSplitResource::Capacity?"capacity":"time")
        << " meeting_fraction=" << p.meetingFraction << " balance_bidirectional=" << truth(p.balanceBidirectional)
        << " cache_buckets=" << truth(p.cacheBucketGraph) << " batch_size=" << p.maxNegativeRoutesPerStart
        << " exact_batch=" << (c.exactMaxNegativeRoutesPerStart?std::to_string(*c.exactMaxNegativeRoutesPerStart):"inherit")
        << " effective_exact_batch=" << c.exactMaxNegativeRoutesPerStart.value_or(p.maxNegativeRoutesPerStart)
        << " pricing_heuristic_seconds=" << p.heuristicTimeLimitSeconds << " pricing_heuristic_labels=" << p.heuristicMaxLabels
        << " pricing_heuristic_early=" << truth(p.heuristicEarlySupply) << " pricing_incumbent=" << optionalNumber(p.incumbentRouteCost)
        << " inherit_routes=" << truth(o.inheritParentRoutes) << " max_catalog_routes=" << o.maxCatalogRoutes
        << " ng=" << truth(c.ng.enabled) << " ng_initial_size=" << c.ng.initialSize << " ng_soft_max_size=" << c.ng.softMaxSize
        << " ng_rounds=" << c.ng.maxAugmentationRounds << " ng_time_fraction=" << c.ng.augmentationTimeFraction
        << " ng_min_improvement=" << c.ng.minimumRelativeImprovement << " ng_full_fallback_rounds=" << c.ng.mandatoryRoundsBeforeFull
        << " ng_adaptive=" << truth(c.ng.adaptive.enabled) << " ng_adaptive_soft_factor=" << c.ng.adaptive.softTimeFactor
        << " ng_adaptive_hard_factor=" << c.ng.adaptive.hardTimeFactor << " ng_adaptive_tail_off=" << c.ng.adaptive.tailOff
        << " ng_recovery_rounds=" << c.ng.adaptive.maxRecoveryRounds << " ng_support_routes=" << c.ng.adaptive.maxSupportRoutes
        << " ng_cycle_length=" << c.ng.adaptive.maxCycleLength
        << " cut_rounds=" << c.cuts.maxRounds << " cut_updates=" << c.cuts.maxUpdatesPerRound
        << " cut_work=" << c.cuts.maxWorkPerNode << " cut_library_bytes=" << c.cuts.maxLibraryBytes
        << " cut_schedule=" << (c.cuts.routeoptSchedule?"routeopt":"legacy")
        << " rank1_search=" << (c.cuts.routeoptSchedule && c.cuts.lm.maxBaseSize==5?"adaptive":"legacy")
        << " domain_updates=" << truth(c.inPlaceDomainUpdates)
        << " cut_node_pricing_seconds=" << c.cuts.nodeMemoryPricingSeconds << " cut_arc_pricing_seconds=" << c.cuts.arcMemoryPricingSeconds
        << " root_cuts=" << truth(c.cuts.rootSchedule.enabled) << " root_cut_rounds=" << c.cuts.rootSchedule.maxRounds
        << " root_cut_updates=" << c.cuts.rootSchedule.maxUpdatesPerRound << " root_cut_work=" << c.cuts.rootSchedule.maxWorkPerNode
        << " root_rcc_active=" << c.cuts.rootSchedule.maxActiveRcc << " root_lm_active=" << c.cuts.rootSchedule.maxActiveLm
        << " root_lm_states_per_customer=" << c.cuts.rootSchedule.maxLmStatesPerCustomer
        << " root_minimum_rounds=" << c.cuts.rootSchedule.minimumRounds << " root_stagnant_rounds=" << c.cuts.rootSchedule.stagnantRounds
        << " root_min_relative_gain=" << c.cuts.rootSchedule.minimumRelativeGain << " root_max_repricing_seconds=" << c.cuts.rootSchedule.maxRepricingSeconds
        << " cut_management=" << truth(c.cuts.management.enabled)
        << " cut_management_policy=" << (c.cuts.routeoptSchedule?"near-zero-dual":"inactive-slack")
        << " cut_dual_tolerance=" << (c.cuts.routeoptSchedule?1e-6:c.cuts.management.dualTolerance)
        << " cut_inactive_closures=" << (c.cuts.routeoptSchedule?1:c.cuts.management.inactiveClosures);
    if(c.cuts.routeoptSchedule)out<<" cut_max_removals=unlimited cut_slack_tolerance=NA";
    else out<<" cut_max_removals="<<c.cuts.management.maxRemovalsPerNode
             <<" cut_slack_tolerance="<<c.cuts.management.slackTolerance;
    out
        << " rcc_candidates=" << c.cuts.rcc.maxCandidates << " rcc_updates=" << c.cuts.rcc.maxNewCuts
        << " rcc_active=" << c.cuts.rcc.maxActiveCuts << " rcc_violation_tolerance=" << c.cuts.rcc.violationTolerance
        << " lm_candidates=" << c.cuts.lm.maxCandidates << " lm_updates=" << c.cuts.lm.maxUpdates
        << " lm_active=" << c.cuts.lm.maxActiveCuts << " lm_memory_limit=" << c.cuts.lm.maxMemory
        << " lm_small_family_updates=" << c.cuts.lm.smallFamilyUpdates
        << " lm_base_size=" << c.cuts.lm.maxBaseSize << " lm_optimize_memory=" << truth(c.cuts.lm.optimizeMemory)
        << " lm_states_per_customer=" << c.cuts.lm.maxStatesPerCustomer
        << " lm_balanced=" << truth(c.cuts.lm.balancedSelection) << " lm_memory=" << static_cast<int>(c.cuts.lm.memoryMode)
        << (p.backwardCacheBytes?" backward_cache_bytes="+std::to_string(p.backwardCacheBytes):"")
        << (c.cuts.lm.perStart?" lm_scope=per-start":"") // Keep the frozen shared options ID.
        << (c.cuts.lm.mixedR1c?" mixed_r1c=true mixed_pairs="+std::to_string(c.cuts.lm.mixedPairsPerStart)+
            " mixed_width="+std::to_string(c.cuts.lm.mixedBeamWidth)+
            " mixed_updates="+std::to_string(c.cuts.lm.mixedMaxUpdates):"")
        << (c.cuts.lm.mixedOnly?" mixed_only=true":"")
        << (c.cuts.lm.mixedCompact?" mixed_selection=compact":"")
        << (c.cuts.management.recheckLmUnion?" lm_retirement=union":"") // Dual-only profiles retain their IDs.
        << " lm_arc_memory_limit=" << c.cuts.lm.maxArcMemory << " lm_shrink=" << truth(c.cuts.lm.shrinkMemory)
        << " lm_violation_tolerance=" << c.cuts.lm.violationTolerance << " lm_support_tolerance=" << c.cuts.lm.supportTolerance
        << " lp_cleanup_min_columns=" << c.lpReuse.cleanupMinColumns << " lp_cleanup_every=" << c.lpReuse.cleanupEvery
        << " lp_cleanup_passes=" << c.lpReuse.maxCleanupPasses << " lp_cleanup_max_remove=" << c.lpReuse.maxColumnsRemoved
        << " lp_max_cached_columns=" << c.lpReuse.maxCachedColumns << " lp_cleanup_min_rc=" << c.lpReuse.minReducedCost
        << " rmp_dual_simplex=" << truth(c.rmp.dualSimplex)
        << " branch_testing=" << truth(o.branchTesting.enabled) << " branch_history=" << truth(o.branchTesting.useHistory)
        << " branch_bkf=" << truth(o.branchTesting.useBkf) << " branch_lp_candidates=" << o.branchTesting.lpCandidates
        << " branch_lp_population=" << o.branchTesting.lpPopulation << " branch_heuristic_population=" << o.branchTesting.heuristicPopulation
        << " branch_heuristic_candidates=" << o.branchTesting.heuristicCandidates << " branch_exact_candidates=" << o.branchTesting.exactCandidates
        << " branch_node_seconds=" << o.branchTesting.nodeSeconds << " branch_stage_seconds=" << o.branchTesting.stageSeconds
        << " branch_lp_seconds=" << o.branchTesting.lpSeconds << " branch_heuristic_seconds=" << o.branchTesting.heuristicSeconds
        << " branch_exact_seconds=" << o.branchTesting.exactSeconds << " branch_heuristic_iterations=" << o.branchTesting.maxHeuristicIterations
        << " branch_exact_iterations=" << o.branchTesting.maxExactIterations << " branch_labels=" << o.branchTesting.maxLabels
        << " injected_rmp_ng=" << truth(bool(c.rmp.ng)) << " injected_rmp_cuts=" << truth(bool(c.rmp.cuts))
        << " injected_incumbent=" << truth(bool(c.stageIncumbent)) << " manual_rcc_sets=[";
    for(std::size_t i=0;i<c.manualRccSets.size();++i) {
        if(i)out<<';';out<<'[';
        for(std::size_t j=0;j<c.manualRccSets[i].size();++j){if(j)out<<',';out<<c.manualRccSets[i][j];}
        out<<']';
    }
    out<<']';
    return out.str();
}

std::string solverOptionsId(const BpOptions& options) {
    std::uint64_t value=14695981039346656037ULL;
    for(unsigned char c:solverOptionFields(options)){value^=c;value*=1099511628211ULL;}
    auto out=stream();out<<std::hex<<std::setw(16)<<std::setfill('0')<<value;return out.str();
}
void writeSolverRunLog(std::ostream& out,const BpOptions& options) {
    out<<"RUN "<<solverOptionFields(options)<<'\n';
}
void writeEffectiveSolverProfile(std::ostream& out,const SolverProfile& profile,std::string_view backend) {
    auto text=stream();
    text<<"CONFIG schema=1 profile="<<std::quoted(profile.name)<<" profile_revision="<<(profile.name=="aligned"?11:1)
        <<" profile_status="<<(profile.name=="aligned"?"candidate":"frozen-defaults")
        <<" solver="<<std::quoted(std::string(backend))<<" options_id="<<solverOptionsId(profile.options)
        << (profile.initialLm?" initial_cuts=lm":"")
        << (profile.options.nodeCg.cuts.lm.perStart?"":" lm_scope=shared")
        << (profile.options.nodeCg.cuts.management.recheckLmUnion?"":" lm_retirement=dual")
        <<' '<<solverOptionFields(profile.options)<<'\n';
    out<<text.str();
}
namespace {
// Read only the finished CG log; no timer, formatting or I/O inside pricing.
// All distances are the variable route cost (no fixedCostAfterTau).
const char* pricingWorkName(RootPricingWork value) {
    switch(value) {
    case RootPricingWork::Initial: return "initial";
    case RootPricingWork::NgRecovery: return "ng_recovery";
    case RootPricingWork::NgStrengthen: return "ng_strengthen";
    case RootPricingWork::NgMandatory: return "ng_mandatory";
    case RootPricingWork::NgRollback: return "ng_rollback";
    case RootPricingWork::CutRcc: return "cut_rcc";
    case RootPricingWork::CutRank1: return "cut_rank1";
    case RootPricingWork::CutArc: return "cut_arc";
    case RootPricingWork::Retirement: return "retirement";
    case RootPricingWork::CutShrink: return "cut_shrink";
    case RootPricingWork::CutRollback: return "cut_rollback";
    case RootPricingWork::CapacityRepair: return "capacity_repair";
    }
    throw std::logic_error("invalid pricing work type");
}
const char* enumerationResultName(EnumerationStatus status) {
    switch(status) {
        case EnumerationStatus::Complete:return "Complete";
        case EnumerationStatus::TimeLimit:return "TimeLimit";
        case EnumerationStatus::ResourceLimit:return "ResourceLimit";
        case EnumerationStatus::Error:return "Error";
        case EnumerationStatus::NotApplicable:return "NotApplicable";
    }
    return "Unknown";
}
void writeTrialProgress(std::ostream& out,const BranchProbeReport& report) {
    out<<" probe_seconds="<<report.seconds<<" probe_cg="<<report.pricingCalls;
    out<<" seed_before="<<report.seedColumns<<" seed_after="<<report.keptSeedColumns;
    out<<" probe_matrix_clones="<<report.cgMatrixClones<<" probe_matrix_fallbacks="<<report.cgMatrixFallbacks;
    constexpr const char* names[]={"lp","heur","exact"};
    double sideSeconds[3]{};
    for(std::size_t k=0;k<report.choices.size();++k) {
        std::size_t pairs=0,sides=0;
        const BranchProbeSample* first=nullptr;
        for(const auto& sample:report.samples)if(static_cast<std::size_t>(sample.level)==k) {
            ++sides;
            sideSeconds[k]+=sample.seconds;
            if(!sample.side)first=&sample;
            else {
                if(first && first->completed && sample.completed &&
                   first->candidate.decision==sample.candidate.decision)++pairs;
                first=nullptr;
            }
        }
        out<<" probe_"<<names[k]<<"="<<report.choices[k].count<<'/'<<sides<<'/'<<pairs;
    }
    // Paired LP setup, screening and scoring are part of the enclosing
    // probe_seconds only. Never add these components to formal pricing.
    out<<" probe_side_seconds="<<sideSeconds[0]<<'/'<<sideSeconds[1]<<'/'<<sideSeconds[2];
}
void writeBranchChoice(std::ostream& out,const BpNodeRecord& node) {
    out<<" parent="<<(node.parentId?std::to_string(*node.parentId):"NA")
       <<" side="<<(node.incomingSide?(*node.incomingSide?"plus":"minus"):"NA");
    if(!node.candidate)return;
    const auto& pick=*node.candidate;
    if(const auto* edge=std::get_if<ArcDecision>(&pick.decision)) {
        auto endpoint=[&](const ArcEndpoint& e) {
            if(e.kind==ArcEndpointKind::Customer)out<<'C'<<e.customerId;
            else if(e.kind==ArcEndpointKind::Source)out<<'S'<<edge->arc.startKey;
            else out<<'R';
        };
        out<<" choice="<<edge->arc.startKey<<':';endpoint(edge->arc.from);out<<'-';endpoint(edge->arc.to);
    } else {
        const auto& pair=std::get<RfDecision>(pick.decision);
        const auto token=[](const RfElement& e){return e.kind==RfElementKind::Customer?'C':'K';};
        out<<" choice=rf:"<<token(pair.first)<<pair.first.key<<'-'<<token(pair.second)<<pair.second.key;
    }
    out<<" flow="<<pick.flow;
}
void writeProgress(std::ostream& out,const BpResult& result) {
    struct Calls { std::size_t light{},heavy{},exact{}; };
    std::map<RootPricingWork,Calls> rootCalls;
    for(const auto& node:result.nodes) {
        std::size_t light=0,heavy=0,exact=0,added=0;
        std::size_t levelCalls=0;
        std::optional<PricingLevel> previous;
        RmpPhase phase=RmpPhase::Feasibility;
        for(const auto& it:node.iterations) {
            added+=it.addedColumns;
            const bool called=it.pricingStatistics.has_value();
            const bool isLight=it.pricingLevel==PricingLevel::Light;
            const bool isHeavy=it.pricingLevel==PricingLevel::Heavy;
            if(called) {
                if(previous!=it.pricingLevel || it.phase!=phase)levelCalls=0;
                previous=it.pricingLevel;
                phase=it.phase;
                ++levelCalls;
                if(isLight)++light;
                else if(isHeavy)++heavy;
                else ++exact;
            }
            if(&node!=&result.nodes.front())continue;
            if(called) {
                auto& totals=rootCalls[it.pricingWork];
                if(isLight)++totals.light;
                else if(isHeavy)++totals.heavy;
                else ++totals.exact;
            }
            // Every exact call; periodic samples and exits for heuristics.
            // Also record verified improvements even on LP-only iterations.
            const bool sample=called && ((!isLight&&!isHeavy) || !it.addedColumns ||
                // Stock cg.cpp prints periodic LP values after 'iter' calls
                // but before the next call. Retain both sides of that boundary.
                !it.heuristicEscalationReason.empty() || levelCalls%30<=1);
            if(!sample && !it.integerImproved && !it.ngMemoryReduced && !it.ngRolledBack)continue;
            const auto lb=it.bound && it.bound->phase==RmpPhase::Cost?
                std::optional<double>{it.bound->lowerBound}:std::nullopt;
            out<<"ROOT_PROGRESS schema=1 stage="<<result.stageId<<" it="<<it.iteration
               <<" phase="<<(it.phase==RmpPhase::Cost?"cost":"feasibility")
               <<" level="<<(!called?"none":isLight?"light":isHeavy?"heavy":"exact")
               <<" light="<<light<<" heavy="<<heavy<<" exact="<<exact
               <<" lp="<<optionalNumber(it.objective)<<" priced_lb="<<optionalNumber(lb)
               <<" integer_proposal="<<optionalNumber(it.integerImproved?it.integerRouteCost:std::nullopt)
               <<" added="<<it.addedColumns<<" cumulative_added="<<added
               <<" level_calls="<<(called?levelCalls:0)<<" real_before="<<it.columnsBefore
               <<" real_after="<<it.columnsAfter
               <<" ng_recovery="<<truth(it.ngRecovery)<<" softbox="<<truth(it.softBoxActive)
               <<" work="<<(called?pricingWorkName(it.pricingWork):"none")
               <<" model="<<it.modelRevision;
            if(!it.ngDecision.empty()) {
                out<<" ng_decision="<<it.ngDecision<<" ng_pass_seconds="<<it.ngPassSeconds
                   <<" ng_reference_seconds="<<it.ngReferenceSeconds<<" ng_repeated="<<it.ngPositiveRepeatedColumns
                   <<" ng_no_successor="<<truth(it.ngNoSuccessor);
            }
            // Only the matching exact certificate owns the priced row set.
            // Includes zero-dual rows. This is not the separator update count.
            if(it.bound) {
                std::size_t rcc=0,lm=0,arc=0,mixed=0;
                if(it.bound->cuts)for(const auto& c:it.bound->cuts->definitions) {
                    if(c.family==Cuts::CutFamily::Rcc)++rcc;
                    if(c.family==Cuts::CutFamily::LmSrc) {
                        ++lm;
                        if(c.mixed())++mixed;
                        if(c.memoryMode==Cuts::LmMemoryMode::Arc ||
                           std::any_of(c.byStart.begin(),c.byStart.end(),[](const auto& e){
                               return e.second.memoryMode==Cuts::LmMemoryMode::Arc;
                           }))++arc; // Count a mixed row once, never once per vehicle.
                    }
                }
                out<<" priced_rcc="<<rcc<<" priced_lm="<<lm<<" priced_arc_lm="<<arc;
                if(mixed)out<<" priced_mixed_r1c="<<mixed;
            } else out<<" priced_rcc=NA priced_lm=NA priced_arc_lm=NA";
            out<<" action="<<std::quoted(it.action)<<'\n';
        }
        if(&node==&result.nodes.front())for(const auto& [work,calls]:rootCalls)
            out<<"ROOT_WORK schema=1 stage="<<result.stageId<<" work="<<pricingWorkName(work)
               <<" light="<<calls.light<<" heavy="<<calls.heavy<<" exact="<<calls.exact<<'\n';
        for(const auto& update:node.upperChanges)
            out<<"UB_PROGRESS schema=1 stage="<<result.stageId<<" node="<<node.context.nodeId
               <<" seconds="<<update.seconds<<" route_ub="<<update.routeCost<<" source="<<update.source<<'\n';
        out<<"BP_PROGRESS schema=1 stage="<<result.stageId<<" node="<<node.context.nodeId
           <<" entry_lb="<<optionalNumber(node.entryGlobalLowerBound)<<" entry_ub="<<optionalNumber(node.entryUpperBound)
           <<" depth="<<node.depth<<" node_lb="<<optionalNumber(node.nodeLowerBound)
           <<" ub_updates="<<node.upperChanges.size()
           <<" work_groups="<<(&node==&result.nodes.front()?rootCalls.size():0)
           <<" status="<<rootStatusName(node.cgStatus)<<" light="<<light<<" heavy="<<heavy
           <<" exact="<<exact<<" added="<<added;
        writeBranchChoice(out,node);
        if(node.probeIndex)writeTrialProgress(out,result.branchProbes.at(*node.probeIndex));
        if(node.enumerationStatus)
            out<<" enum_status="<<enumerationResultName(*node.enumerationStatus)
               <<" enum_threshold="<<node.enumerationThreshold<<" enum_labels="<<node.enumerationLabels
               <<" enum_joins="<<node.enumerationJoins<<" enum_candidates="<<node.enumerationCandidates
               <<" enum_routes="<<node.enumeratedRoutes<<" support_labels="<<node.completionLabels
               <<" support_reused="<<node.reusedLabels
               <<" support_checks="<<node.completionChecks<<" support_prunes="<<node.completionPrunes
               <<" support_step="<<node.enumerationStep
               <<" enum_inspections="<<node.inspectionRounds<<" enum_inspection_added="<<node.inspectionAdded
               <<" enum_fixed_columns="<<node.inspectionFixed
               <<" enum_search_seconds="<<node.routeEnumerationSeconds<<" enum_final_seconds="<<node.finalMipSeconds
               <<" enum_solver_seconds="<<node.finalSolverSeconds<<" enum_recovered_rows="<<node.recoveredRows;
        out<<" action="<<std::quoted(node.action)<<'\n';
    }
}
}
void writeSolverMetrics(std::ostream& out,const BpResult& result) {
    long double optimize=0,read=0,verify=0,registration=0,snapshot=0;
    std::size_t observations=0,heuristicRestarts=0,rootNgRuns=0;
    std::size_t mixedEvaluations=0,mixedSelected=0,mixedViolated=0;
    double mixedSearchSeconds=0;
    for(const auto& node:result.nodes) {
        rootNgRuns+=node.rootNgPreprocessStarted?1:0;
        for(const auto& round:node.cutRounds) {
            mixedEvaluations+=round.discovery.mixedEvaluations;
            mixedViolated+=round.discovery.mixedViolated;
            mixedSelected+=round.discovery.mixedAccepted;
            mixedSearchSeconds+=round.discovery.mixedSearchSeconds;
        }
    }
    std::optional<std::size_t> exactBatchMin,exactBatchMax,heuristicBatchMin,heuristicBatchMax;
    for(const auto& node:result.nodes)for(const auto& it:node.iterations) {
        optimize+=it.rmpData.optimizeSeconds;read+=it.rmpData.readSeconds;verify+=it.rmpData.verificationSeconds;
        registration+=it.registrationSeconds;snapshot+=it.snapshotSeconds;++observations;
        heuristicRestarts+=it.heuristicRestartedAfterExact?1:0;
        if(it.pricingBatchSize) {
            auto& minimum=it.pricingLevel==PricingLevel::Exact?exactBatchMin:heuristicBatchMin;
            auto& maximum=it.pricingLevel==PricingLevel::Exact?exactBatchMax:heuristicBatchMax;
            minimum=std::min(minimum.value_or(it.pricingBatchSize),it.pricingBatchSize);
            maximum=std::max(maximum.value_or(it.pricingBatchSize),it.pricingBatchSize);
        }
    }
    const auto batch=[](const std::optional<std::size_t>& value){return value?std::to_string(*value):"NA";};
    auto text=stream();
    text<<"METRICS schema=1 stage="<<result.stageId<<" observations="<<observations
        <<" elapsed_seconds="<<result.seconds<<" lp_total_seconds="<<result.lpSeconds
        <<" lp_optimize_seconds="<<optimize<<" lp_read_seconds="<<read<<" lp_verify_seconds="<<verify
        <<" registration_seconds="<<registration<<" snapshot_seconds="<<snapshot
        <<" light_seconds="<<result.lightPricingSeconds<<" heavy_seconds="<<result.heavyPricingSeconds
        <<" exact_seconds="<<result.exactPricingSeconds<<" graph_seconds="<<result.pricingStatistics.graphBuildSeconds
        <<" light_calls="<<result.lightPricingCalls<<" heavy_calls="<<result.heavyPricingCalls<<" exact_calls="<<result.exactPricingCalls
        <<" heuristic_restarts="<<heuristicRestarts
        <<" heuristic_backward_soft_stops="<<result.pricingStatistics.heuristicBackwardSoftStops
        <<" heuristic_forward_soft_stops="<<result.pricingStatistics.heuristicForwardSoftStops
        <<" heuristic_join_soft_stops="<<result.pricingStatistics.heuristicJoinSoftStops
        <<" heuristic_partial_backward_groups="<<result.pricingStatistics.heuristicPartialBackwardGroups
        <<" heuristic_joined_negative_candidates="<<result.pricingStatistics.heuristicJoinedNegativeCandidates
        <<" join_duplicate_candidates="<<result.pricingStatistics.joinDuplicateCandidates
        <<" heuristic_rc_duplicate_candidates="<<result.pricingStatistics.heuristicRcDuplicateCandidates
        <<" exact_batch_min="<<batch(exactBatchMin)<<" exact_batch_max="<<batch(exactBatchMax)
        <<" heuristic_batch_min="<<batch(heuristicBatchMin)<<" heuristic_batch_max="<<batch(heuristicBatchMax)
        <<" cut_seconds="<<result.cutStatistics.seconds<<" pool_seconds="<<result.poolMipSeconds
        <<" pool_closure_calls="<<result.poolMipClosureCalls
        <<" branch_probe_seconds="<<result.branchTestingSeconds<<" cg_iterations="<<result.cgIterations
        <<" enumeration_calls="<<result.enumerationCalls<<" enumeration_complete="<<result.enumerationCompletions
        <<" enumeration_closed="<<result.enumerationClosedNodes<<" enumeration_routes="<<result.enumerationRoutes
        <<" enumeration_seconds="<<result.enumerationSeconds
        <<" enumeration_labels="<<result.enumerationLabels<<" enumeration_fixed_arcs="<<result.enumerationFixedArcs
        <<" enumeration_join_checks="<<result.enumerationJoinChecks<<" enumeration_bound_prunes="<<result.enumerationBoundPrunes
        <<" ng_reductions="<<result.ngReductions<<" ng_rollbacks="<<result.ngRollbacks
        <<" ng_recovery_rounds="<<result.ngRecoveryRounds<<" ng_memory_removed="<<result.ngMemoryEntriesRemoved
        <<" root_ng_runs="<<rootNgRuns
        <<" added_columns="<<result.addedColumns<<" inherited_columns="<<result.inheritedColumns<<" catalog_routes="<<result.catalogRoutes
        <<" catalog_peak_routes="<<result.peakCatalogRoutes<<" catalog_retired_routes="<<result.retiredCatalogRoutes
        <<" lp_cleanup_calls="<<result.lpReuse.cleanupCalls<<" lp_columns_removed="<<result.lpReuse.removedColumns
        <<" lp_domain_updates="<<result.lpReuse.domainUpdates<<" lp_domain_fallbacks="<<result.lpReuse.domainFallbacks
        <<" lp_clones="<<result.lpReuse.clonedModels<<" lp_clone_fallbacks="<<result.lpReuse.cloneFallbacks
        <<" branch_bkf_f="<<result.branchTesting.f
        <<" lp_cold_builds="<<result.lpReuse.coldBuilds
        <<" nodes="<<result.nodesSolved<<" labels="<<result.pricingStatistics.generatedLabels
        <<" search_cutoff="<<optionalNumber(result.searchCutoff)<<" cutoff_pruned_nodes="<<result.cutoffPrunedNodes
        <<" dominance_checks="<<result.pricingStatistics.dominanceChecks
        <<" join_checks="<<result.pricingStatistics.joinChecks<<" join_seconds="<<result.pricingStatistics.joinSeconds
        <<" join_bucket_bound_checks="<<result.pricingStatistics.joinBucketBoundChecks
        <<" join_bucket_bound_skips="<<result.pricingStatistics.joinBucketBoundSkips
        <<" join_suffix_bound_skips="<<result.pricingStatistics.joinSuffixBoundSkips
        <<" backward_index_reuses="<<result.pricingStatistics.backwardIndexReuses
        <<" backward_cache_hits="<<result.pricingStatistics.backwardCacheHits
        <<" backward_cache_skipped_arcs="<<result.pricingStatistics.backwardCacheSkippedArcs
        <<" backward_cache_fallbacks="<<result.pricingStatistics.backwardCacheFallbacks
        <<" capacity_split_starts="<<result.pricingStatistics.capacitySplitStarts
        <<" capacity_frontier_stops="<<result.pricingStatistics.capacityFrontierStops
        <<" certified_visit_starts="<<result.pricingStatistics.certifiedVisitStarts
        <<" certified_visit_backward_groups="<<result.pricingStatistics.certifiedVisitBackwardGroups
        <<" visit_comparisons_skipped="<<result.pricingStatistics.visitComparisonsSkipped
        <<" forward_reverse_visit_dominations="<<result.pricingStatistics.forwardReverseVisitDominations
        <<" backward_reverse_visit_dominations="<<result.pricingStatistics.backwardReverseVisitDominations
        <<" forward_seconds="<<result.pricingStatistics.forwardSeconds<<" backward_seconds="<<result.pricingStatistics.backwardSeconds
        <<" graph_builds="<<result.pricingStatistics.graphBuilds<<" cache_hits="<<result.pricingStatistics.graphCacheHits
        <<" cut_calls="<<result.cutStatistics.calls<<" cut_rounds="<<result.cutStatistics.rounds
        <<" cut_rcc="<<result.cutStatistics.newRcc<<" cut_lm="<<result.cutStatistics.newLm
        <<" cut_retired_rcc="<<result.cutStatistics.retiredRcc<<" cut_retired_lm="<<result.cutStatistics.retiredLm
        <<" cut_union_checks="<<result.cutStatistics.unionChecks<<" cut_union_kept="<<result.cutStatistics.unionKept
        <<" cut_arc_conversions="<<result.cutStatistics.arcConversions<<" cut_round_rollbacks="<<result.cutStatistics.roundRollbacks
        <<" first_incumbent_seconds="<<optionalNumber(result.firstIncumbentSeconds)
        <<" lower_bound="<<optionalNumber(result.lowerBound)<<" upper_bound="<<optionalNumber(result.upperBound)
        <<" lp_detail_is_nested=true";
    if(mixedSearchSeconds>0 || mixedEvaluations || mixedSelected)
        text<<" mixed_evaluations="<<mixedEvaluations<<" mixed_violated="<<mixedViolated
            <<" mixed_selected="<<mixedSelected<<" mixed_search_seconds="<<mixedSearchSeconds;
    if(!result.nodes.empty()) {
        const auto& root=result.nodes.front();
        text<<" root_lower_bound="<<optionalNumber(root.nodeLowerBound)<<" root_lp_objective="<<optionalNumber(root.lpObjective)
            <<" root_lp="<<optionalNumber(root.lpObjective)<<" root_status="<<rootStatusName(root.cgStatus)
            <<" root_lp_closed="<<truth(root.cgStatus==RootCgStatus::LpConverged)
            <<" root_seconds="<<root.seconds<<" root_action="<<std::quoted(root.action);
    }
    text<<'\n';
    if(!result.nodes.empty()) {
        const auto& root=result.nodes.front();
        for(std::size_t i=0;i<root.cutRounds.size();++i) {
            const auto& r=root.cutRounds[i];
            text<<"ROOT_CUT schema=1 stage="<<result.stageId<<" index="<<i
                <<" family="<<(r.family==Cuts::CutFamily::Rcc?"rcc":"lm")<<" status="<<static_cast<int>(r.status)
                <<" old_revision="<<r.oldRevision<<" new_revision="<<r.newRevision<<" updates="<<r.updates
                <<" logical_round="<<r.logicalRound<<" priced_revision="<<(r.pricedRevision?std::to_string(*r.pricedRevision):"NA")
                <<" baseline_reset="<<int(r.resetBaseline)<<" rolled_back="<<int(r.rolledBack)
                <<" active_rcc_before="<<r.activeRccBefore<<" active_lm_before="<<r.activeLmBefore
                <<" mean_route_length="<<optionalNumber(r.averageRouteLength)
                <<" separation_memory="<<(!r.separationByStart.empty()?"per-start":
                    !r.separationMemory?"NA":*r.separationMemory==Cuts::LmMemoryMode::Arc?"arc":"node");
            if(!r.separationByStart.empty()) {
                text<<" lm_start_modes=";
                bool first=true;
                for(const auto& [key,mode]:r.separationByStart) {
                    text<<(first?"":",")<<key<<':'<<(mode==Cuts::LmMemoryMode::Node?"node":"arc");
                    first=false;
                }
            }
            if(r.discovery.mixedSeeds || r.discovery.mixedAccepted)
                text<<" mixed_seeds="<<r.discovery.mixedSeeds<<" mixed_evaluations="<<r.discovery.mixedEvaluations
                    <<" mixed_violated="<<r.discovery.mixedViolated<<" mixed_selected="<<r.discovery.mixedAccepted
                    <<" mixed_search_seconds="<<r.discovery.mixedSearchSeconds;
            text
                <<" candidates="<<r.candidateCount<<" work="<<r.work<<" seconds="<<r.seconds
                <<" discovery_work="<<r.discoveryWork<<" commit_work="<<r.commitWork
                <<" discovery_seconds="<<r.discovery.seconds<<" nonzero_columns="<<r.discovery.nonzeroColumns
                <<" high_seeds="<<r.discovery.highSeeds<<" high_evaluations="<<r.discovery.highEvaluations
                <<" high_permutations="<<r.discovery.highPermutations<<" high_moves="<<r.discovery.highMoves
                <<" high_seconds="<<r.discovery.highSeconds<<" memory_calls="<<r.discovery.memoryCalls
                <<" memory_seconds="<<r.discovery.memorySeconds<<" selections="<<r.discovery.selections
                <<" selection_seconds="<<r.discovery.selectionSeconds<<" verification_seconds="<<r.discovery.verificationSeconds
                <<" bound_before="<<optionalNumber(r.boundBefore)<<" bound_after="<<optionalNumber(r.boundAfter)
                <<" before_retirement_revision="<<(r.referenceBeforeRetirement?std::to_string(*r.referenceBeforeRetirement):"NA")
                <<" repricing_seconds="<<optionalNumber(r.repricingSeconds)
                <<" effective_round_limit="<<r.effectiveMaxRounds<<" effective_work_limit="<<r.effectiveMaxWork
                <<" effective_update_limit="<<r.effectiveMaxUpdates<<" effective_rcc_limit="<<r.effectiveMaxActiveRcc
                <<" effective_lm_limit="<<r.effectiveMaxActiveLm<<" states_per_customer="<<r.effectiveStatesPerCustomer
                <<" message="<<std::quoted(r.message)<<'\n';
        }
        text<<"ROOT_CUT_STOP schema=1 stage="<<result.stageId<<" reason="<<cutStopName(root.cutStatistics.stopReason)
            <<" root_schedule="<<truth(root.cutStatistics.rootScheduleUsed)
            <<" root_status="<<rootStatusName(root.cgStatus)<<" root_lp_closed="<<truth(root.cgStatus==RootCgStatus::LpConverged)
            <<" rounds="<<root.cutStatistics.rounds<<" work="<<root.cutStatistics.work<<'\n';
        writeProgress(text,result);
    }
    out<<text.str();
}
}
