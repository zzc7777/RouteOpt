/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of enumeration.hpp: elementary half-route enumeration,
 * SAME complete node-set dominance and improving-domain concatenation.
 * Existing Work/BackwardSearch retain resource and lm-SRC propagation.
 * Unlike ordinary pricing, no visited-SUBSET dominance or candidate cap.
 * Bounds relax resources and nonnegative lm costs, never the real routes. */
#include "node_enumeration.hpp"
#include "bidirectional_internal.hpp"
#include "cut_controller.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <unordered_map>

namespace RouteOpt::Application::DVRP {
namespace {
using namespace PricingDetail;
using Signature=std::vector<unsigned char>;
using SetLabels=std::unordered_map<routeOptLong,std::vector<std::size_t>>;
void require(bool yes,const char* message) {if(!yes)throw std::invalid_argument(message);}
double finite(double x) {if(!std::isfinite(x))throw std::runtime_error("enumeration nonfinite arithmetic");return x;}
double down(double x) {return std::nextafter(finite(x),-INF);}
struct RouteLimit {};
struct BranchSignature {
    const Work& w;
    std::map<DirectedArc,std::size_t> rows;
    explicit BranchSignature(const Work& work):w(work) {
        for(const auto& [arc,value]:w.duals.branches)rows.emplace(arc,rows.size());
    }
    Signature empty() const {return Signature(rows.size(),0);}
    Signature extend(Signature s,int from,int to) const {
        if(rows.empty())return s; // RF/no-ng has no explicit arc-row signature.
        auto ep=[&](int i){return i==0?ArcEndpoint{ArcEndpointKind::Source,0}:
            i==w.data.n()+1?ArcEndpoint{ArcEndpointKind::Return,0}:
            ArcEndpoint{ArcEndpointKind::Customer,w.data.stage.customers[i-1].id};};
        if(auto it=rows.find(projectArc(w.start.startKey,ep(from),ep(to),w.data.context.strategy));it!=rows.end()) {
            require(s[it->second]<255,"enumeration branch signature overflow");++s[it->second];
        }
        return s;
    }
};
// Up-to-n-customer walks are a relaxation of every elementary completion.
// Keep direction, RCC and branch prices; dropping nonnegative lm carries is safe.
// nextafter rounds every DP sum down. The caller additionally preserves the
// CG numerical guard (this is the same floating protocol, not rational proof).
struct CompletionBounds {
    Work& w;
    std::vector<std::vector<double>> suffix, prefix, toHead;
    std::vector<std::vector<bool>> allowed;
    CompletionBounds(Work& work,double threshold,EnumerationResult& output):w(work) {
        const int n=w.data.n(),sink=n+1;
        suffix.assign(n+1,std::vector<double>(n+1,INF));
        prefix.assign(n+1,std::vector<double>(n+1,INF));
        toHead.assign(n+1,std::vector<double>(n+1,INF));
        allowed.assign(n+1,std::vector<bool>(n+2,true));
        auto edge=[&](int i,int j){return down(down(w.arc(i,j)-w.branchDual(i,j))-w.cutDual(i,j));};
        for(int i=0;i<=n;++i)if(w.arcAllowed(i,sink))suffix[0][i]=edge(i,sink);
        prefix[0][0]=w.labels[0].rc;
        for(int visits=0;visits<=n;++visits) {
            w.budget.check();
            if(visits) {
                prefix[visits]=prefix[visits-1];suffix[visits]=suffix[visits-1];
                for(int i=0;i<=n;++i)for(int j=1;j<=n;++j)if(i!=j&&w.arcAllowed(i,j)) {
                    w.budget.checkDominance();
                    const double step=down(edge(i,j)-w.customerDual(j));
                    if(std::isfinite(prefix[visits-1][i]))
                        prefix[visits][j]=std::min(prefix[visits][j],down(prefix[visits-1][i]+step));
                    if(std::isfinite(suffix[visits-1][j]))
                        suffix[visits][i]=std::min(suffix[visits][i],down(step+suffix[visits-1][j]));
                }
            }
            for(int j=1;j<=n;++j)for(int i=0;i<=n;++i)
                if(i!=j&&w.arcAllowed(i,j)&&std::isfinite(prefix[visits][i]))
                    toHead[visits][j]=std::min(toHead[visits][j],down(prefix[visits][i]+edge(i,j)));
        }
        // Route-level RC fixing: if even this walk relaxation cannot fit an arc
        // into the improving domain, no feasible elementary route can use it.
        for(int i=0;i<=n;++i)for(int j=1;j<=sink;++j) {
            w.budget.check();double best=INF;
            if(i!=j&&w.arcAllowed(i,j)) {
                if(j==sink) {
                    for(int used=0;used<=n;++used)if(std::isfinite(prefix[used][i]))
                        best=std::min(best,down(prefix[used][i]+edge(i,j)));
                } else {
                    for(int used=0;used<n;++used)
                        if(std::isfinite(prefix[used][i])&&std::isfinite(suffix[n-used-1][j]))
                            best=std::min(best,down(down(prefix[used][i]+down(edge(i,j)-w.customerDual(j)))+suffix[n-used-1][j]));
                }
            }
            if(best>threshold){allowed[i][j]=false;++output.fixedArcs;}
        }
    }
};
struct Collector {
    Work& w;
    BackwardSearch& backward;
    EnumerationResult& out;
    const EnumerationOptions& options;
    double threshold;
    using Key=std::tuple<int,std::vector<int>,std::vector<int>>;
    std::map<Key,std::size_t> representatives;
    void add(std::size_t forward,std::size_t back,double cost,double rc) {
        w.budget.check();if(rc>threshold)return;
        StageRoute route;route.startKey=w.start.startKey;
        for(auto id=forward;w.labels.at(id).vertex!=0;id=w.labels[id].predecessor)
            route.customerSequence.push_back(w.data.stage.customers[w.labels[id].vertex-1].id);
        std::reverse(route.customerSequence.begin(),route.customerSequence.end());
        if(back!=NO_LABEL)for(auto id=back;backward.labels.at(id).vertex!=w.data.n()+1;id=backward.labels[id].predecessor)
            route.customerSequence.push_back(w.data.stage.customers[backward.labels[id].vertex-1].id);
        if(!routeAllowed(route,w.data.context))return;
        auto checked=w.validateSequence(std::move(route),cost,rc);
        std::vector<int> set=checked.route.customerSequence;std::sort(set.begin(),set.end());
        require(std::adjacent_find(set.begin(),set.end())==set.end(),"enumeration repeated customer");
        std::vector<int> coefficients(w.duals.branches.size());
        if(!w.duals.branches.empty()) {
            const auto arcs=routeBranchArcs(checked.route,w.data.context.strategy);
            std::size_t at=0;
            for(const auto& [a,y]:w.duals.branches)coefficients[at++]=static_cast<int>(std::count(arcs.begin(),arcs.end(),a));
        }
        Key key{w.start.startKey,std::move(set),std::move(coefficients)};++out.candidateRoutes;
        // Collector lives per start, output IDs are global across all starts.
        const auto it=representatives.find(key);
        if(it!=representatives.end()) {
            auto& old=out.columns.at(it->second);
            if(checked.cost<old.cost || (checked.cost==old.cost && checked.route.customerSequence<old.route.customerSequence)) {
                old.cost=checked.cost;old.route=std::move(checked.route);
            }
        } else {
            if(out.columns.size()>=options.maxRoutes)throw RouteLimit{};
            const auto id=out.columns.size();representatives.emplace(std::move(key),id);
            out.columns.push_back({id,std::move(checked.route),checked.cost,-1});
        }
    }
    void direct(std::size_t id,const CompletionBounds& bound) {
        const auto& l=w.labels[id];const int sink=w.data.n()+1;
        if((l.vertex==0&&w.start.kind==StartKind::Origin)||l.pendingNext!=-1||!bound.allowed[l.vertex][sink]
            ||!w.rfAllowed(l.visited,true)||!w.arcAllowed(l.vertex,sink))return;
        const double distance=w.arc(l.vertex,sink);
        if(l.time+distance>w.data.stage.returnDepot.deadline+TOLERANCE)return;
        add(id,NO_LABEL,finite(l.cost+distance),finite(l.rc+distance-w.branchDual(l.vertex,sink)));
    }
};
void enumerateStart(Work& w,EnumerationResult& out,const EnumerationOptions& options,double threshold) {
    const int n=w.data.n();const double meeting=w.start.startTime+(w.data.stage.returnDepot.deadline-w.start.startTime)*.5;
    w.forwardLimit=meeting;
    CompletionBounds bounds(w,threshold,out);
    SearchWorkspace backMemory;
    BackwardSearch back(w,backMemory,w.start.remainingCapacity,meeting);
    BranchSignature signatures(w);
    std::vector<Signature> backSignatures{signatures.empty()},frontSignatures{signatures.empty()};
    std::vector<SetLabels> backSets(n+2),frontSets(n+2);
    std::deque<std::size_t> queue{0};
    // Store all nondominated representatives WITHIN the SAME complete set.
    // The extra true-cost condition makes representative replacement valid in
    // the final integer model, even when cut coefficients depend on sequence.
    while(!queue.empty()) {
        w.budget.check();const auto id=queue.front();queue.pop_front();
        if(!back.labels[id].active)continue;
        for(int j=1;j<=n;++j)if(bounds.allowed[j][back.labels[id].vertex])if(auto next=back.extend(id,j)) {
            const auto remaining=n-static_cast<int>(next->visits);
            if(!std::isfinite(bounds.toHead[remaining][j])||down(next->rc+bounds.toHead[remaining][j])>threshold){++out.boundPrunes;continue;}
            auto signature=signatures.extend(backSignatures[id],j,back.labels[id].vertex);
            auto& group=backSets[j][next->visited];bool dominated=false;
            for(auto other:group)if(back.labels[other].active&&backSignatures[other]==signature
                &&back.labels[other].cost<=next->cost&&back.dominates(back.labels[other],*next)){dominated=true;break;}
            if(dominated)continue;
            for(auto other:group)if(back.labels[other].active&&backSignatures[other]==signature
                &&next->cost<=back.labels[other].cost&&back.dominates(*next,back.labels[other]))back.labels[other].active=false;
            const auto retained=back.retain(std::move(*next));backSignatures.push_back(std::move(signature));
            group.push_back(retained);queue.push_back(retained);
        }
    }
    w.otherRetainedLabels=back.labels.size();
    Collector collector{w,back,out,options,threshold};
    queue.push_back(0);
    while(!queue.empty()) {
        w.budget.check();const auto id=queue.front();queue.pop_front();
        if(!w.labels[id].active)continue;
        collector.direct(id,bounds);
        for(int j=1;j<=n;++j)if(bounds.allowed[w.labels[id].vertex][j])if(auto next=w.extend(id,j)) {
            const auto remaining=n-static_cast<int>(next->visits);
            if(!std::isfinite(bounds.suffix[remaining][j])||down(next->rc+bounds.suffix[remaining][j])>threshold){++out.boundPrunes;continue;}
            auto signature=signatures.extend(frontSignatures[id],w.labels[id].vertex,j);
            auto& group=frontSets[j][next->visited];bool dominated=false;
            for(auto other:group)if(w.labels[other].active&&frontSignatures[other]==signature
                &&w.labels[other].cost<=next->cost&&w.dominates(w.labels[other],*next)){dominated=true;break;}
            if(dominated)continue;
            for(auto other:group)if(w.labels[other].active&&frontSignatures[other]==signature
                &&next->cost<=w.labels[other].cost&&w.dominates(*next,w.labels[other]))w.labels[other].active=false;
            const auto retained=w.retain(std::move(*next));frontSignatures.push_back(std::move(signature));
            group.push_back(retained);queue.push_back(retained);
        }
    }
    std::vector<std::vector<std::size_t>> suffixes(n+1);
    for(std::size_t id=1;id<back.labels.size();++id)if(back.labels[id].active)suffixes[back.labels[id].vertex].push_back(id);
    for(auto& ids:suffixes)std::sort(ids.begin(),ids.end(),[&](auto a,auto b){return back.labels[a].rc<back.labels[b].rc;});
    for(std::size_t id=0;id<w.labels.size();++id)if(w.labels[id].active) {
        const auto& front=w.labels[id];
        for(int j=1;j<=n;++j) {
            w.budget.check();if(!bounds.allowed[front.vertex][j]||!w.arcAllowed(front.vertex,j)
                ||(front.pendingNext!=-1&&front.pendingNext!=j))continue;
            const auto& c=w.data.stage.customers[j-1];const double distance=w.arc(front.vertex,j);
            const double earliest=finite(std::max(front.time+distance,c.readyTime)+c.serviceTime);
            const double bridge=finite(distance-w.branchDual(front.vertex,j)-w.cutDual(front.vertex,j));
            for(auto tail:suffixes[j]) {
                w.budget.checkDominance();++out.joinChecks;const auto& b=back.labels[tail];
                double rc=finite(front.rc+bridge+b.rc);if(rc>threshold)break;
                if(earliest>b.time||front.load+b.load>w.start.remainingCapacity+TOLERANCE
                    ||(front.visited&b.visited).any()||(b.pendingNext!=-1&&b.pendingNext!=front.vertex))continue;
                for(std::size_t cut=0;cut<w.lmPenalties.size();++cut)
                    if(w.lmArcRetains(cut,front.vertex,j)&&int(w.residue(front,cut))+int(back.residue(b,cut))>=w.lmDenominators[cut])
                        rc=finite(rc+w.lmPenalties[cut]);
                collector.add(id,tail,finite(front.cost+distance+b.cost),rc);
            }
        }
    }
}
}

EnumerationResult enumerateImprovingRoutes(std::shared_ptr<const StageData> data,const RootCgResult& cg,
    double upper,const EnumerationOptions& options,double remainingSeconds) {
    const auto began=Clock::now();EnumerationResult out;PricingStatistics stats;
    try {
        require(data!=nullptr,"enumeration null stage data");
        require(std::isfinite(upper)&&upper>=0,"enumeration invalid verified upper bound");
        require(std::isfinite(remainingSeconds)&&remainingSeconds>=0&&std::isfinite(options.timeLimitSeconds)
            &&options.timeLimitSeconds>=0&&std::isfinite(options.maxRelativeGap)&&options.maxRelativeGap>=0,"enumeration invalid budget");
        if(!options.enabled){out.message="enumeration disabled";return out;}
        if(cg.status!=RootCgStatus::LpConverged||!cg.snapshot||!cg.snapshot->bound||!cg.snapshot->lp.duals
            ||cg.snapshot->lp.phase!=RmpPhase::Cost) {out.message="requires closed Cost LP";return out;}
        const auto& lp=cg.snapshot->lp;const auto& bound=*cg.snapshot->bound;const auto& duals=*lp.duals;
        require(cg.data==data,"enumeration closure belongs to different stage data");
        require(lp.stageId==data->stage.stageId&&bound.stageId==lp.stageId&&cg.stageId==lp.stageId
            &&lp.modelRevision==bound.modelRevision&&duals.modelRevision==lp.modelRevision
            &&lp.stamp==bound.stamp&&duals.stamp==lp.stamp&&cg.stamp==lp.stamp
            &&lp.context==bound.context&&duals.context==lp.context&&cg.context==lp.context
            &&bound.phase==RmpPhase::Cost&&duals.phase==RmpPhase::Cost&&!duals.heuristicOnly
            &&lp.cuts==bound.cuts&&duals.cuts==lp.cuts&&duals.ng==lp.ng
            &&cg.cuts==lp.cuts&&cg.ng==lp.ng&&lp.status==RmpLpStatus::OptimalRmp
            &&lp.artificialSum&&std::abs(*lp.artificialSum)<=TOLERANCE,"enumeration stale closure certificate");
        require(std::isfinite(bound.lowerBound)&&std::isfinite(bound.minimumReducedCost)
            &&std::isfinite(bound.rcRoundingGuard)&&bound.rcRoundingGuard>=0,"enumeration invalid bound");
        validateCutDuals(lp.cuts,duals);
        out.stageId=lp.stageId;out.modelRevision=lp.modelRevision;out.stamp=lp.stamp;out.context=lp.context;
        out.upperBound=upper;out.certifiedLowerBound=bound.lowerBound;
        if(upper-bound.lowerBound>options.maxRelativeGap*std::max(1.,std::abs(upper))) {
            out.message="improving-domain relative gap exceeds trigger";return out;
        }
        const double delta=std::min(0.,bound.minimumReducedCost-bound.rcRoundingGuard);
        // With <= cuts and nonnegative route variables, c(x)>=D+sum rc*x.
        // There are <=m routes. For a selected r: c(x)>=L+rc(r)-delta.
        // Preserve a boundary band instead of accidentally excluding ties.
        const double guard=std::max(TOLERANCE,finite(bound.rcRoundingGuard*double(data->n()+3)));
        out.reducedCostThreshold=std::nextafter(finite(upper-bound.lowerBound+delta+guard),INF);
        PricingOptions pricing;pricing.timeLimitSeconds=std::min(remainingSeconds,options.timeLimitSeconds);
        pricing.maxLabels=options.maxLabels;pricing.level=PricingLevel::Exact;
        Budget budget{began,pricing};budget.check();
        PreparedStage prepared(data,lp.context);prepared.cuts=lp.cuts;
        // In ng nodes, retain explicit branch-row prices but give enumeration
        // full visit memory. This temporary state is NEVER installed in the LP.
        if(lp.ng)prepared.ng=fullNgState(*lp.ng);
        auto physicalDuals=duals;physicalDuals.relaxCapacity=false;
        const RoundCosts costs(prepared,physicalDuals,budget);
        std::vector<const StartSpec*> starts{&data->stage.originStart};
        for(const auto& start:data->stage.externalStarts)starts.push_back(&start);
        for(const auto* start:starts) {
            budget.check();SearchWorkspace storage;Work work(prepared,*start,physicalDuals,budget,stats,&storage,&costs);
            enumerateStart(work,out,options,out.reducedCostThreshold);++out.startsCompleted;
        }
        budget.check();out.status=EnumerationStatus::Complete;
        out.message="complete elementary improving-domain representatives; all starts finished";
    } catch(const Interrupted& e) {
        out.status=e.status==PricingStatus::TimeLimit?EnumerationStatus::TimeLimit:EnumerationStatus::ResourceLimit;out.message=e.message;
    } catch(const RouteLimit&) {out.status=EnumerationStatus::ResourceLimit;out.message="enumeration route cap";
    } catch(const std::bad_alloc&) {out.status=EnumerationStatus::ResourceLimit;out.message="enumeration allocation limit";
    } catch(const std::exception& e) {out.status=EnumerationStatus::Error;out.message=e.what();}
    if(out.status!=EnumerationStatus::Complete)out.columns.clear();
    out.generatedLabels=stats.generatedLabels;out.dominanceChecks=stats.dominanceChecks;
    out.seconds=std::chrono::duration<double>(Clock::now()-began).count();return out;
}
}
