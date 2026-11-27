/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of the LP -> pricing -> add-column loop in
 * packages/application/cvrp/src/main/src/cg.cpp. Shared node loop with ng and
 * immutable cut state. Cut separation runs only after exact LP closure.
 * The independent test oracle is NOT a dependency of this production file. */
#include "root_cg_controller.hpp"
#include "node_cg_internal.hpp"
#include "cut_controller.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace RouteOpt::Application::DVRP {
    namespace {
        using Clock = std::chrono::steady_clock;
        struct NumericalFailure : std::runtime_error { using std::runtime_error::runtime_error; };
        using NodeCgDetail::Stop;
        using NodeCgDetail::validateCutOptions;
        using NodeCgDetail::nextCuts;
        void require(bool ok, const char* why) {
            if (!ok) throw std::runtime_error(std::string("root CG: ")+why);
        }
        bool near(double a, double b) {
            return std::isfinite(a) && std::isfinite(b)
                && std::abs(a-b) <= TOLERANCE*std::max({1.0,std::abs(a),std::abs(b)});
        }
        double finite(double x) {
            if (!std::isfinite(x)) throw NumericalFailure("root CG: nonfinite arithmetic");
            return x;
        }
        void nonnegative(double x) { require(std::isfinite(x) && x>=0,"invalid time limit or gap tolerance"); }
        bool sameRoute(const StageRoute& a, const StageRoute& b) {
            return a.startKey==b.startKey && a.customerSequence==b.customerSequence;
        }
        void validateLp(const StageProblem& s, const RmpLpResult& lp) {
            require(lp.status==RmpLpStatus::OptimalRmp && lp.duals && lp.objective && lp.artificialSum,
                    "missing optimal RMP data");
            require(lp.phase==RmpPhase::Cost || lp.phase==RmpPhase::Feasibility,"unknown LP phase");
            const auto& d=*lp.duals;
            require(lp.stageId==s.stageId && d.stageId==lp.stageId
                    && d.modelRevision==lp.modelRevision && d.phase==lp.phase && d.context==lp.context
                    && d.stamp==lp.stamp && d.ng==lp.ng && d.cuts==lp.cuts,"stale LP/dual context");
            validateCutDuals(lp.cuts,d);
            require(normalizeBranches(s,lp.context)==lp.context,"noncanonical LP branch context");
            require(lp.stamp.ngRevision==(lp.ng?lp.ng->revision:0),"LP ng revision mismatch");
            if(lp.ng) {
                const auto rows=ngBranchRows(lp.context);require(rows.size()==d.branches.size(),"LP branch dual count mismatch");
                for(const auto& a:rows){require(d.branches.contains(a),"missing branch dual");finite(d.branches.at(a));}
            } else require(d.branches.empty(),"branch dual without ng domain");
            require(d.customers.size()==s.customers.size() && d.externalStarts.size()==s.externalStarts.size(),
                    "dual key count mismatch");
            for (const auto& c:s.customers) {
                require(d.customers.contains(c.id),"missing customer dual"); finite(d.customers.at(c.id));
            }
            for (const auto& k:s.externalStarts) {
                require(d.externalStarts.contains(k.startKey),"missing external dual"); finite(d.externalStarts.at(k.startKey));
            }
            require(finite(*lp.objective)>=-TOLERANCE && finite(*lp.artificialSum)>=-TOLERANCE,"negative LP objective/artificial mass");
            if (lp.phase==RmpPhase::Cost)
                require(*lp.artificialSum<=TOLERANCE && lp.routeCost && near(*lp.routeCost,*lp.objective),
                        "cost phase not a verified real-route LP");
        }
        void validateWitness(const StageProblem& s, const RmpDuals& duals, const PricedRoute& r) {
            require(duals.ng?ngRouteAllowed(r.route,*duals.ng,duals.context):routeAllowed(r.route,duals.context),"witness violates node branch restrictions");
            const StartSpec* start=&s.originStart;
            if (r.route.startKey!=0) {
                const auto it=std::find_if(s.externalStarts.begin(),s.externalStarts.end(),
                    [&](const auto& k){return k.startKey==r.route.startKey;});
                require(it!=s.externalStarts.end(),"unknown route start"); start=&*it;
            }
            require(start->kind==StartKind::External || !r.route.customerSequence.empty(),"empty origin route");
            std::set<int> seen;
            double cost=0, time=start->startTime, load=0, dualSum=0;
            auto previous=start->location;
            for (int id:r.route.customerSequence) {
                require(duals.ng || seen.insert(id).second,"repeated customer in pricing witness");
                const auto it=std::find_if(s.customers.begin(),s.customers.end(),[&](const auto& c){return c.id==id;});
                require(it!=s.customers.end(),"unknown customer in witness");
                const auto& c=*it;
                const double distance=routeOptDistance(previous,c.location);
                cost=finite(cost+distance); load=finite(load+c.demand);
                time=std::max(finite(time+distance),c.readyTime);
                require(time<=c.dueDate+TOLERANCE && load<=start->remainingCapacity+TOLERANCE,"infeasible witness");
                time=finite(time+c.serviceTime); previous=c.location;
                dualSum=finite(dualSum+duals.customers.at(id));
            }
            const double last=routeOptDistance(previous,s.returnDepot.location);
            cost=finite(cost+last);
            require(finite(time+last)<=s.returnDepot.deadline+TOLERANCE,"infeasible witness return");
            double rc=finite((duals.phase==RmpPhase::Cost?cost:0)-dualSum);
            if (r.route.startKey) rc=finite(rc-duals.externalStarts.at(r.route.startKey));
            if(duals.ng && !duals.branches.empty())for(const auto& a:routeBranchArcs(r.route,duals.context.strategy))
                if(auto it=duals.branches.find(a);it!=duals.branches.end())rc=finite(rc-it->second);
            if(duals.cuts)for(auto [id,value]:evaluateCuts(*duals.cuts,r.route))rc=finite(rc-value*duals.cutDuals.at(id));
            require(near(cost,r.cost) && near(rc,r.reducedCost),"witness cost/reduced cost mismatch");
        }
    }

    // Narrow internal policies are also called directly by deterministic tests.
    // Not an injectable solver framework, and not part of the public header/API.
    namespace RootCgDetail {
        double remainingTime(double total, double elapsed) {
            nonnegative(total); nonnegative(elapsed); return std::max(0.0,total-elapsed);
        }
        std::optional<RootCgStatus> classifyPricingStatus(PricingStatus status) {
            switch (status) {
                case PricingStatus::Complete: return {};
                case PricingStatus::TimeLimit: return RootCgStatus::TimeLimit;
                case PricingStatus::ResourceLimit: return RootCgStatus::ResourceLimit;
                default: return RootCgStatus::Error;
            }
        }
        void requireColumnProgress(std::size_t before, std::size_t after) {
            require(after>before,"all negative candidates already exist; no column progress");
        }
        void validatePricingResult(const StageProblem& s, const RmpLpResult& lp,
                                   const PricingResult& p, PricingBackend backend) {
            validateLp(s,lp);
            require(p.status==PricingStatus::Complete && p.level==PricingLevel::Exact,"incomplete/heuristic pricing cannot supply a certificate");
            require(p.direction==PricingDirection::Forward || p.direction==PricingDirection::Bidirectional,"unknown exact pricing direction");
            require(p.stageId==lp.stageId && p.modelRevision==lp.modelRevision && p.phase==lp.phase
                    && p.backend==backend && p.context==lp.context && p.stamp==lp.stamp && p.cuts==lp.cuts,"pricing context/backend mismatch");
            std::set<int> expected{0}, actual, witnessed;
            std::set<std::pair<int,std::vector<int>>> candidateRoutes;
            for (const auto& k:s.externalStarts) expected.insert(k.startKey);
            std::map<int,const PricedRoute*> negative;
            for (const auto& k:p.starts) {
                require(expected.contains(k.startKey) && actual.insert(k.startKey).second,"unknown/duplicate priced start");
                require(k.hasFeasibleRoute==k.minimumReducedCost.has_value()
                        && k.hasFeasibleRoute==k.bestRoute.has_value(),"inconsistent feasible/minimum/witness flags");
                if (!k.hasFeasibleRoute) continue;
                require(k.bestRoute->route.startKey==k.startKey,"witness start mismatch");
                validateWitness(s,*lp.duals,*k.bestRoute);
                // These values are copies of the SAME result, not independently summed values.
                require(*k.minimumReducedCost==k.bestRoute->reducedCost,"minimum/witness rc mismatch");
                if (*k.minimumReducedCost<RC_TOLERANCE) negative.emplace(k.startKey,&*k.bestRoute);
            }
            require(actual==expected,"not all starts were priced");
            for (const auto& r:p.candidates) {
                require(candidateRoutes.emplace(r.route.startKey,r.route.customerSequence).second && negative.contains(r.route.startKey),
                        "unexpected/duplicate pricing candidate");
                const auto& best=*negative.at(r.route.startKey);
                require(r.reducedCost<RC_TOLERANCE && (r.reducedCost>=best.reducedCost || near(r.reducedCost,best.reducedCost)),
                        "candidate inconsistent with negative minimum");
                if(sameRoute(r.route,best.route)) {
                    require(r.cost==best.cost && r.reducedCost==best.reducedCost,"candidate minimum witness mismatch");
                    witnessed.insert(r.route.startKey);
                }
                validateWitness(s,*lp.duals,r);
            }
            require(witnessed.size()==negative.size(),"negative minimum without candidate");
        }

        void validateHeuristicResult(const StageProblem& s,const RmpLpResult& lp,const PricingResult& p,PricingBackend backend) {
            validateLp(s,lp);
            require((p.level==PricingLevel::Light||p.level==PricingLevel::Heavy) && p.starts.empty(),"heuristic published exact evidence");
            require(p.direction==PricingDirection::Forward,"heuristic direction mismatch");
            require(p.status==PricingStatus::HeuristicFinished||p.status==PricingStatus::HeuristicLimit,"invalid heuristic status");
            require(p.stageId==lp.stageId&&p.modelRevision==lp.modelRevision&&p.phase==lp.phase&&p.context==lp.context&&p.backend==backend&&p.stamp==lp.stamp&&p.cuts==lp.cuts,"heuristic context mismatch");
            std::set<std::pair<int,std::vector<int>>> seen;
            for(const auto& c:p.candidates){
                require(c.reducedCost<RC_TOLERANCE && seen.emplace(c.route.startKey,c.route.customerSequence).second,"invalid/duplicate heuristic column");
                validateWitness(s,*lp.duals,c);
            }
        }
        RootCgBound computeBound(const StageProblem& s, const RmpLpResult& lp, const PricingResult& p) {
            validatePricingResult(s,lp,p,p.backend);
            RootCgBound b; b.stageId=s.stageId; b.modelRevision=lp.modelRevision; b.phase=lp.phase;
            b.context=lp.context;b.stamp=lp.stamp;b.cuts=lp.cuts;
            b.rowCount=s.customers.size()+s.externalStarts.size()+lp.duals->branches.size(); b.rmpObjective=*lp.objective;
            double absDualSum=0, witnessScale=0;
            auto addDual=[&](double y) {
                b.dualSum=finite(b.dualSum+y); absDualSum=finite(absDualSum+std::abs(y));
                if (lp.phase==RmpPhase::Feasibility) b.minimumReducedCost=std::min(b.minimumReducedCost,finite(1-y));
            };
            for (const auto& [id,y]:lp.duals->customers) addDual(y);
            for (const auto& [key,y]:lp.duals->externalStarts) addDual(y);
            for (const auto& [a,y]:lp.duals->branches) addDual(y);
            if(lp.cuts)for(const auto& c:lp.cuts->definitions) {
                const double y=lp.duals->cutDuals.at(c.id);
                // Cuts have no artificial variable; do NOT put 1-y into the Phase-I minimum.
                b.dualSum=finite(b.dualSum+finite(c.rhs*y));
                // Includes zero-RHS/nonzero-dual cuts and per-route repeated coefficients.
                absDualSum=finite(absDualSum+finite(std::abs(y)*std::max({1.,double(c.rhs),double(s.customers.size())})));
            }
            for (const auto& k:p.starts) if (k.minimumReducedCost) {
                b.minimumReducedCost=std::min(b.minimumReducedCost,finite(*k.minimumReducedCost));
                witnessScale=std::max({witnessScale,std::abs(*k.minimumReducedCost),k.bestRoute->cost});
            }
            if (!near(b.dualSum,b.rmpObjective)) throw NumericalFailure("root CG: RMP objective/dual sum mismatch");
            // In exact arithmetic sum(z)<=m since every column covers >=1 RHS-one row.
            // Use a conservative floating allowance, NOT an interval/rational certificate.
            const double m=static_cast<double>(b.rowCount), eps=std::numeric_limits<double>::epsilon();
            if (b.rowCount) {
                const double scale=finite(1+std::abs(b.rmpObjective)+absDualSum+witnessScale);
                b.rcRoundingGuard=finite(64*eps*(static_cast<double>(s.customers.size())+2+lp.duals->branches.size()+lp.duals->cutDuals.size())*scale);
                const double correction=finite(m*finite(b.minimumReducedCost-b.rcRoundingGuard));
                b.sumRoundingGuard=finite(64*eps*(m+2)*finite(1+absDualSum+std::abs(correction)));
                b.lowerBound=finite(std::nextafter(finite(b.dualSum+correction-b.sumRoundingGuard),
                                                  -std::numeric_limits<double>::infinity()));
            }
            b.gap=finite(b.rmpObjective-b.lowerBound);
            if (b.gap<0) throw NumericalFailure("root CG: lower bound exceeds feasible RMP objective");
            if (lp.phase==RmpPhase::Cost) {
                b.totalLowerBound=finite(b.lowerBound+s.fixedCostAfterTau);
                b.totalRmpObjective=finite(b.rmpObjective+s.fixedCostAfterTau);
            }
            return b;
        }
        RootCgStatus classifyBound(const RmpLpResult& lp, const RootCgBound& b, double absolute, double relative) {
            nonnegative(absolute); nonnegative(relative);
            require(b.stageId==lp.stageId && b.modelRevision==lp.modelRevision && b.phase==lp.phase && b.context==lp.context && b.stamp==lp.stamp && b.cuts==lp.cuts,
                    "stale bound");
            finite(b.lowerBound); finite(b.gap); finite(b.rmpObjective);
            require(b.gap>=0,"negative gap");
            if (lp.phase==RmpPhase::Feasibility) {
                require(lp.artificialSum && *lp.artificialSum>TOLERANCE,"zero artificial mass must switch phase");
                return b.lowerBound>TOLERANCE ? RootCgStatus::LpInfeasible : RootCgStatus::NumericalUnresolved;
            }
            const double tolerance=finite(absolute+relative*std::max(1.0,std::abs(b.rmpObjective)));
            return b.gap<=tolerance ? RootCgStatus::LpConverged : RootCgStatus::NumericalUnresolved;
        }
        // The caller resets this snapshot whenever it replaces the model. No borrowed storage escapes.
        std::size_t updateSnapshot(std::optional<RootCgSnapshot>& snapshot,const RmpLpResult& lp,
                                   const std::vector<RmpColumn>& columns) {
            static_assert(std::is_nothrow_move_constructible_v<RmpColumn>);
            require(lp.status==RmpLpStatus::OptimalRmp && lp.lambda.size()==columns.size(),"invalid snapshot input");
            if(!snapshot) {
                snapshot.emplace(lp,columns,std::nullopt); // Failed construction leaves optional empty.
                return columns.size();
            }
            const auto& old=snapshot->lp;
            require(old.stageId==lp.stageId && old.context==lp.context && old.stamp==lp.stamp
                    && old.ng==lp.ng && old.cuts==lp.cuts && old.modelRevision<=lp.modelRevision,"snapshot from another model/domain");
            const auto prefix=snapshot->columns.size();
            require(prefix==old.lambda.size() && prefix<=columns.size(),"invalid snapshot prefix");
            // Prepare new route copies before touching the old logical snapshot.
            std::vector<RmpColumn> added(columns.begin()+prefix,columns.end());
            auto& saved=snapshot->columns;
            if(saved.capacity()<columns.size())
                saved.reserve(std::max(columns.size(),std::max(std::size_t(16),saved.capacity()*2)));
            // Keep the owned columns, but reconstruct the LP by COPY. In particular, do not
            // move-assign nested optional/maps: MSVC debug iterators may allocate during moves.
            try {
                for(auto& column:added)saved.push_back(std::move(column));
                auto savedColumns=std::move(saved);
                snapshot.reset();
                snapshot.emplace(lp,std::move(savedColumns),std::nullopt);
            } catch(...) {snapshot.reset();throw;}
            return added.size();
        }
    }

    static RootCgResult solveNode(const StageProblem& s,const BranchContext& context,const RootCgOptions& o,
                                  StageSolveSession* shared,const NodeState* node) {
        const auto began=Clock::now();
        RootCgResult result; result.stageId=s.stageId; result.backend=o.pricing.backend;
        result.direction=o.pricing.direction;
        auto elapsed=[&]{return std::chrono::duration<double>(Clock::now()-began).count();};
        auto remaining=[&] {
            const double left=RootCgDetail::remainingTime(o.timeLimitSeconds,elapsed());
            if (left<=0) throw Stop{RootCgStatus::TimeLimit,"root total time budget exhausted"};
            return left;
        };
        try {
            result.context=normalizeBranches(s,context);
            nonnegative(o.timeLimitSeconds); nonnegative(o.rmp.timeLimitSeconds); nonnegative(o.pricing.timeLimitSeconds);
            nonnegative(o.absoluteGapTolerance); nonnegative(o.relativeGapTolerance);
            validateCutOptions(o.cuts);
            require(o.cuts.mode==CutMode::Off || result.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
            require(o.pricing.level==PricingLevel::Exact,"CG exact fallback must use Exact pricing options");
            require(o.pricing.direction==PricingDirection::Forward || o.pricing.direction==PricingDirection::Bidirectional,"unknown pricing direction");
            if(o.pricing.direction==PricingDirection::Bidirectional) {
                require(result.context.strategy!=BranchStrategy::RyanFoster,"RF + bidirectional pricing is not supported");
                require(std::isfinite(o.pricing.meetingFraction)&&o.pricing.meetingFraction>=0&&o.pricing.meetingFraction<=1,"invalid meeting fraction");
            }
            if(o.useHeuristicPricing){nonnegative(o.lightTimeLimitSeconds);nonnegative(o.heavyTimeLimitSeconds);}
            require(o.pricing.backend==PricingBackend::PlainLabeling || o.pricing.backend==PricingBackend::BucketGraph,
                    "unknown pricing backend");
            require(o.pricing.backend!=PricingBackend::BucketGraph || o.pricing.bucketCount>0,"bucketCount must be positive");
            remaining();
            std::unique_ptr<StageSolveSession> local;
            if(!shared){local=std::make_unique<StageSolveSession>(s);shared=local.get();} remaining();
            require(!o.rmp.ng,"CG owns ng domain; configure RootCgOptions.ng instead");
            require(!o.rmp.cuts,"CG owns cut state; use manualRccSets or NodeState.cuts");
            result.cuts=shared->withRccCuts(o.manualRccSets,node?node->cuts:nullptr);
            result.cutStatistics.inherited=node && node->cuts?node->cuts->definitions.size():0;
            if(result.cuts) {
                validateCutState(*result.cuts,*shared->data());
                require(result.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
            }
            if(o.ng.enabled) {
                ngBranchRows(result.context);nonnegative(o.ng.augmentationTimeFraction);nonnegative(o.ng.minimumRelativeImprovement);
                require(o.ng.augmentationTimeFraction<=1 && o.ng.initialSize>0 && o.ng.softMaxSize>0,"invalid ng options");
                result.ng=node&&node->ng?node->ng:makeNgState(shared->data(),o.ng.initialSize);
                validateNgState(*result.ng,*shared->data());
            } else require(!node || !node->ng,"inherited ng domain with ng disabled");
            auto ro=o.rmp;ro.ng=result.ng;ro.cuts=result.cuts;
            auto model=shared->makeRmp(result.context,ro); remaining();
            auto& pricing=shared->pricing();pricing.bindContext(result.context);pricing.bindNg(result.ng);pricing.bindCuts(result.cuts);remaining();
            if(node){auto seed=*node;seed.ng=result.ng;model->addRoutes(shared->seeds(seed));result.inheritedColumns=model->columns().size();remaining();}
            if (o.addInitialRoutes) { model->addInitialRoutes(); remaining(); }
            auto registrationBegan=Clock::now();
            result.inheritableRoutes=shared->remember(model->columns());
            double initialRegistrationSeconds=std::chrono::duration<double>(Clock::now()-registrationBegan).count();
            std::size_t initialRegisteredColumns=model->columns().size();
            auto remember=[&](RootCgIteration& log) {
                const auto begin=Clock::now();
                const auto size=model->columns().size();
                auto& mapping=result.inheritableRoutes;
                require(mapping.size()<=size,"route registration prefix exceeds current model");
                const auto added=size-mapping.size();
                if(added) {
                    // Reserve BEFORE registering, so returned IDs can be committed without allocation.
                    if(mapping.capacity()<size)mapping.reserve(std::max(size,std::max(std::size_t(16),mapping.capacity()*2)));
                    const auto ids=shared->remember(std::span<const RmpColumn>(model->columns()).subspan(mapping.size()));
                    mapping.insert(mapping.end(),ids.begin(),ids.end());
                }
                log.registrationSeconds+=std::chrono::duration<double>(Clock::now()-begin).count();
                log.registeredColumns+=added;
            };
            NodeCgDetail::NgProgress ngProgress;
            auto level=o.useHeuristicPricing?PricingLevel::Light:PricingLevel::Exact;
            auto advance=[&] {level=level==PricingLevel::Light?PricingLevel::Heavy:PricingLevel::Exact;};
            // A new ng/cut domain owns a fresh model and a fresh LP-column mapping.
            // Only the scalar valid bound and stage route identities survive.
            auto rebuild=[&](const std::vector<StageRoute>& keep,RootCgIteration& log) {
                result.snapshot.reset();result.inheritableRoutes.clear();
                result.status=RootCgStatus::Error;
                model.reset();remaining();model=shared->makeRmp(result.context,ro);
                model->addRoutes(keep);if(o.addInitialRoutes)model->addInitialRoutes();
                remember(log);pricing.bindNg(result.ng);pricing.bindCuts(result.cuts);
                level=o.useHeuristicPricing?PricingLevel::Light:PricingLevel::Exact;
                remaining();
            };
            for (;;) {
                auto& rmp=*model;
                remaining();
                if (result.iterations.size()>=o.maxIterations)
                    throw Stop{RootCgStatus::IterationLimit,"maximum number of root LP solves reached"};
                auto& log=result.iterations.emplace_back();
                log.registrationSeconds=std::exchange(initialRegistrationSeconds,0.);
                log.registeredColumns=std::exchange(initialRegisteredColumns,0);
                log.iteration=result.iterations.size(); log.stageId=s.stageId;
                log.nodeId=result.context.nodeId;
                if(result.ng)for(const auto& memory:result.ng->neighborhoods)log.ngMaxNeighborhood=std::max(log.ngMaxNeighborhood,memory.count());
                log.columnsBefore=log.columnsAfter=rmp.columns().size();
                log.lpTimeLimit=std::min(o.rmp.timeLimitSeconds,remaining());
                const auto lp=rmp.solveLp(log.lpTimeLimit);
                log.phase=lp.phase; log.modelRevision=lp.modelRevision; log.lpStatus=lp.status;
                log.lpSeconds=lp.solveSeconds; log.objective=lp.objective; log.artificialSum=lp.artificialSum;
                log.rmpData=lp.dataStatistics;
                if (lp.status==RmpLpStatus::OptimalRmp) {
                    validateLp(s,lp);log.ngBranchRows=lp.duals->branches.size();
                    require(lp.context==result.context,"LP belongs to another node");
                    require(lp.lambda.size()==rmp.columns().size(),"LP/column snapshot size mismatch");
                    const auto snapshotBegin=Clock::now();
                    log.copiedSnapshotColumns=RootCgDetail::updateSnapshot(result.snapshot,lp,rmp.columns());
                    log.snapshotSeconds=std::chrono::duration<double>(Clock::now()-snapshotBegin).count();
                }
                remaining();
                if (lp.status!=RmpLpStatus::OptimalRmp)
                    throw Stop{lp.status==RmpLpStatus::TimeLimit?RootCgStatus::TimeLimit:RootCgStatus::Error,lp.message};
                if (lp.phase==RmpPhase::Feasibility && *lp.artificialSum<=TOLERANCE) {
                    log.action="enter cost phase"; rmp.enterCostPhase();
                    level=o.useHeuristicPricing?PricingLevel::Light:PricingLevel::Exact;
                    log.elapsedSeconds=elapsed(); remaining(); continue;
                }
                auto po=o.pricing; po.timeLimitSeconds=std::min(po.timeLimitSeconds,remaining());
                po.level=level;log.pricingLevel=level;
                if(level!=PricingLevel::Exact){po.heuristicTimeLimitSeconds=level==PricingLevel::Light?o.lightTimeLimitSeconds:o.heavyTimeLimitSeconds;
                    po.heuristicMaxLabels=level==PricingLevel::Light?o.lightMaxLabels:o.heavyMaxLabels;}
                log.pricingTimeLimit=po.timeLimitSeconds;
                const auto p=pricing.price(*lp.duals,po);
                log.pricingStatus=p.status; log.pricingSeconds=p.seconds;
                log.pricingDirection=p.direction;
                require(p.direction==(level==PricingLevel::Exact?po.direction:PricingDirection::Forward),"actual pricing direction mismatch");
                log.pricingStatistics=p.statistics;
                remaining();
                if(level!=PricingLevel::Exact && (p.status==PricingStatus::HeuristicFinished||p.status==PricingStatus::HeuristicLimit)) {
                    RootCgDetail::validateHeuristicResult(s,lp,p,o.pricing.backend);
                    std::vector<StageRoute> routes;for(const auto& c:p.candidates)routes.push_back(c.route);
                    const auto ids=rmp.addRoutes(routes);
                    log.columnsAfter=rmp.columns().size();log.addedColumns=log.columnsAfter-log.columnsBefore;
                    for(std::size_t i=0;i<ids.size();++i)require(near(rmp.columns().at(ids[i]).cost,p.candidates[i].cost),"heuristic column cost mismatch");
                    remember(log);
                    if(log.addedColumns==0 || p.status==PricingStatus::HeuristicLimit){advance();log.action="advance pricing level (no proof)";}
                    else log.action="add heuristic columns (no proof)";
                    log.elapsedSeconds=elapsed();remaining();continue;
                }
                if (const auto stop=RootCgDetail::classifyPricingStatus(p.status)) throw Stop{*stop,p.message};
                RootCgDetail::validatePricingResult(s,lp,p,o.pricing.backend);
                for (const auto& k:p.starts) log.minimumReducedCosts.emplace(k.startKey,k.minimumReducedCost);
                remaining();
                if (!p.candidates.empty()) {
                    std::vector<StageRoute> routes;
                    for (const auto& c:p.candidates) routes.push_back(c.route);
                    const auto ids=rmp.addRoutes(routes);
                    log.columnsAfter=rmp.columns().size(); log.addedColumns=log.columnsAfter-log.columnsBefore;
                    RootCgDetail::requireColumnProgress(log.columnsBefore,log.columnsAfter);
                    require(ids.size()==p.candidates.size(),"added column ID count mismatch");
                    for (std::size_t i=0;i<ids.size();++i)
                        require(near(rmp.columns().at(ids[i]).cost,p.candidates[i].cost),"RMP/pricing column cost mismatch");
                    remember(log);
                    log.action="add columns"; log.elapsedSeconds=elapsed(); remaining(); continue;
                }
                auto bound=RootCgDetail::computeBound(s,lp,p);
                log.bound=bound; result.snapshot->bound=bound;
                if(bound.phase==RmpPhase::Cost)
                    result.retainedLowerBound=std::max(result.retainedLowerBound.value_or(0),bound.lowerBound);
                result.status=RootCgDetail::classifyBound(lp,bound,o.absoluteGapTolerance,o.relativeGapTolerance);
                result.message=result.status==RootCgStatus::LpConverged?"root LP gap closed (not an integer solution)":
                    result.status==RootCgStatus::LpInfeasible?"positive full Phase-I lower bound: real-route LP infeasible":
                    "complete pricing, but numerical bound does not certify termination";
                if(result.ng && result.status==RootCgStatus::LpConverged) {
                    const auto refinement=NodeCgDetail::nextNg(s,node,o,lp,bound,rmp.columns(),result,log,ngProgress,elapsed,remaining);
                    const auto& next=refinement.state;const bool mandatory=refinement.mandatory;
                    if(next) {
                        std::vector<StageRoute> keep;
                        for(const auto& col:rmp.columns()) {remaining();if(ngRouteAllowed(col.route,*next,result.context))keep.push_back(col.route);else ++result.ngFilteredColumns;}
                        ngProgress.previousBound=bound.lowerBound;
                        if(mandatory)++result.ngMandatoryAugmentations;else ++result.ngAugmentations;
                        result.ng=next;ro.ng=next;
                        log.action=mandatory?"mandatory ng refinement":"selective ng augmentation";log.elapsedSeconds=elapsed();
                        rebuild(keep,log);continue;
                    }
                }
                const bool separationAllowed=o.cuts.mode!=CutMode::Off &&
                    (o.cuts.scope==CutScope::EveryNode || (node?node->depth==0:result.context.decisions.empty()));
                if(result.status==RootCgStatus::LpConverged && separationAllowed) {
                    const auto maxSeconds=std::chrono::duration<double>(Clock::time_point::max()-Clock::now()).count()/2;
                    const auto deadline=Clock::now()+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(std::min(remaining(),maxSeconds)));
                    auto next=nextCuts(*shared,lp,rmp.columns(),o.cuts,deadline,result);
                    if(next) {
                        std::vector<StageRoute> keep;keep.reserve(rmp.columns().size());
                        for(const auto& col:rmp.columns()){remaining();keep.push_back(col.route);}
                        result.cuts=next;ro.cuts=next;
                        log.action="commit cuts and rebuild Phase-I";log.elapsedSeconds=elapsed();
                        rebuild(keep,log);continue;
                    }
                }
                log.action=result.message; log.elapsedSeconds=elapsed(); remaining(); break;
            }
        } catch (const Stop& e) { result.status=e.status; result.message=e.message; }
        catch (const RouteCatalogLimit& e) { result.status=RootCgStatus::ResourceLimit; result.message=e.what(); }
        catch (const NumericalFailure& e) { result.status=RootCgStatus::NumericalUnresolved; result.message=e.what(); }
        catch (const std::bad_alloc&) { result.status=RootCgStatus::ResourceLimit; result.message="root CG allocation failed"; }
        catch (const std::exception& e) { result.status=RootCgStatus::Error; result.message=e.what(); }
        // Includes destruction of the local pricing/RMP. Cooperative budget, not hard real-time.
        result.seconds=elapsed();
        if(result.cuts){result.cutStatistics.active=result.cuts->definitions.size();
            for(const auto& c:result.cuts->definitions)result.cutStatistics.maxMemory=std::max(result.cutStatistics.maxMemory,c.memory.size());}
        if (std::isfinite(o.timeLimitSeconds) && o.timeLimitSeconds>=0 && result.seconds>=o.timeLimitSeconds
            && (result.status==RootCgStatus::LpConverged || result.status==RootCgStatus::LpInfeasible)) {
            result.status=RootCgStatus::TimeLimit; result.message="root time budget exhausted during result finalization";
        }
        if (!result.iterations.empty()) {
            auto& last=result.iterations.back(); last.elapsedSeconds=result.seconds;
            if (result.status!=RootCgStatus::LpConverged && result.status!=RootCgStatus::LpInfeasible) last.action=result.message;
        }
        return result;
    }
    RootCgResult DVRP_RootCgController::solve(const StageProblem& s,const RootCgOptions& o) const {
        return solve(s,BranchContext{},o);
    }
    RootCgResult DVRP_RootCgController::solve(const StageProblem& s,const BranchContext& c,const RootCgOptions& o) const {
        return solveNode(s,c,o,nullptr,nullptr);
    }
    RootCgResult DVRP_NodeSolver::solve(StageSolveSession& session,const NodeState& node,const RootCgOptions& o) const {
        return solveNode(session.data()->stage,node.context,o,&session,&node);
    }

}
