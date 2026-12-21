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
#include <utility>
#include <deque>

namespace RouteOpt::Application::DVRP {
    double RootCgBound::integerRouteLowerBound(const StageProblem& s) const {
        // VRPTW ceilTransformedNumberRelated, applied to a fully priced bound.
        // routeOptDistance truncates every arc to d/10. An integer solution
        // has n customer arrivals and at most n+|K| returns (including empty
        // continuations). All summands are nonnegative. Protect both the grid
        // boundary and reconstruction of a witness by floating additions.
        if(phase!=RmpPhase::Cost || stageId!=s.stageId || !(lowerBound>0.) || !std::isfinite(lowerBound))
            return lowerBound;
        const double guard=std::max(1e-8,64*std::numeric_limits<double>::epsilon()*
            (2.*s.customers.size()+s.externalStarts.size()+4.)*(lowerBound+1.));
        if(guard>=.01)return lowerBound;
        return std::max(lowerBound,std::ceil((lowerBound-guard)*10.)/10.-guard);
    }

    namespace {
        using Clock = std::chrono::steady_clock;
        struct NumericalFailure : std::runtime_error { using std::runtime_error::runtime_error; };
        using NodeCgDetail::Stop;
        using NodeCgDetail::validateCutOptions;
        using NodeCgDetail::nextCuts;
        using NodeCgDetail::manageCuts;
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
            require(!d.heuristicOnly,"search dual cannot be an original LP certificate");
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
            require((lp.softBoxActive || finite(*lp.objective)>=-TOLERANCE) && finite(*lp.artificialSum)>=-TOLERANCE,"negative LP objective/artificial mass");
            require(lp.relaxCapacity==d.relaxCapacity && d.capacityDuals.size()==(d.relaxCapacity?s.externalStarts.size():0),"capacity dual identity mismatch");
            if (lp.phase==RmpPhase::Cost && !lp.softBoxActive)
                require(*lp.artificialSum<=TOLERANCE && lp.routeCost && near(*lp.routeCost,*lp.objective),
                        "cost phase not a verified real-route LP");
        }
        double validateWitness(const StageProblem& s, const RmpDuals& duals, const PricedRoute& r,
                               bool compareReducedCost=true) {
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
                require(time<=c.dueDate+TOLERANCE && (duals.relaxCapacity || load<=start->remainingCapacity+TOLERANCE),"infeasible witness");
                time=finite(time+c.serviceTime); previous=c.location;
                dualSum=finite(dualSum+duals.customers.at(id));
            }
            const double last=routeOptDistance(previous,s.returnDepot.location);
            cost=finite(cost+last);
            require(finite(time+last)<=s.returnDepot.deadline+TOLERANCE,"infeasible witness return");
            double rc=finite((duals.phase==RmpPhase::Cost?cost:0)-dualSum);
            if (r.route.startKey) rc=finite(rc-duals.externalStarts.at(r.route.startKey));
            if(r.route.startKey && duals.capacityDuals.contains(r.route.startKey))rc=finite(rc-load*duals.capacityDuals.at(r.route.startKey));
            if(duals.ng && !duals.branches.empty())for(const auto& a:routeBranchArcs(r.route,duals.context.strategy))
                if(auto it=duals.branches.find(a);it!=duals.branches.end())rc=finite(rc-it->second);
            if(duals.cuts)for(auto [id,value]:evaluateCuts(*duals.cuts,r.route))rc=finite(rc-value*duals.cutDuals.at(id));
            require(near(cost,r.cost) && (!compareReducedCost || near(rc,r.reducedCost)),"witness cost/reduced cost mismatch");
            return rc;
        }
    }

    namespace NodeCgDetail {
        namespace {
            bool sameDualDomain(const RmpDuals& a,const RmpDuals& b) {
                return a.stageId==b.stageId && a.phase==b.phase && a.context==b.context
                    && a.stamp==b.stamp && a.ng==b.ng && a.cuts==b.cuts && a.relaxCapacity==b.relaxCapacity;
            }
            template<class Map> void requireKeys(const Map& a,const Map& b) {
                require(a.size()==b.size(),"stabilization dual key count mismatch");
                for(const auto& [key,value]:a) {
                    require(b.contains(key),"stabilization missing dual key");
                    finite(value);finite(b.at(key));
                }
            }
            void requireDualKeys(const RmpDuals& a,const RmpDuals& b) {
                requireKeys(a.customers,b.customers);requireKeys(a.externalStarts,b.externalStarts);
                requireKeys(a.branches,b.branches);requireKeys(a.cutDuals,b.cutDuals);requireKeys(a.capacityDuals,b.capacityDuals);
            }
        }
        void DualStabilizer::reset() {center_.reset();consecutive_=0;forceRaw_=false;}
        RmpDuals DualStabilizer::prepare(const RmpDuals& raw,PricingLevel level,const DualStabilizationOptions& o) {
            require(!raw.heuristicOnly,"stabilization requires an original dual");
            require(std::isfinite(o.centerWeight) && o.centerWeight>=0 && o.centerWeight<1,
                    "invalid stabilization center weight");
            require(!o.enabled || o.maxConsecutiveRounds>0,"stabilization round limit must be positive");
            if(!o.enabled || o.centerWeight==0 || level==PricingLevel::Exact || raw.phase!=RmpPhase::Cost) {
                reset();return raw;
            }
            if(center_ && !sameDualDomain(*center_,raw))reset();
            if(!center_ || forceRaw_ || consecutive_>=o.maxConsecutiveRounds) {
                center_=raw;forceRaw_=false;consecutive_=0;return raw;
            }
            requireDualKeys(raw,*center_);
            auto search=raw;bool changed=false;
            auto blend=[&](auto& target,const auto& old) {
                for(auto& [key,value]:target) {
                    const double mixed=finite(std::lerp(value,old.at(key),o.centerWeight));
                    changed|=mixed!=value;value=mixed;
                }
            };
            blend(search.customers,center_->customers);blend(search.externalStarts,center_->externalStarts);
            blend(search.branches,center_->branches);blend(search.cutDuals,center_->cutDuals);blend(search.capacityDuals,center_->capacityDuals);
            search.heuristicOnly=changed;
            if(changed)++consecutive_;else {center_=raw;consecutive_=0;}
            return search;
        }
        bool DualStabilizer::observe(const RmpDuals& raw,const RmpDuals& search,std::size_t added) {
            require(!raw.heuristicOnly && sameDualDomain(raw,search) && raw.modelRevision==search.modelRevision,
                    "stabilization observation belongs to another LP");
            if(!center_)return false;
            if(search.heuristicOnly && !added) {
                center_=raw;forceRaw_=true;consecutive_=0;return true;
            }
            center_=added?search:raw;
            return false;
        }
        std::vector<PricedRoute> validatedSearchCandidates(const StageProblem& s,const RmpLpResult& lp,
            const RmpDuals& search,const PricingResult& p,PricingBackend backend,PricingDirection direction) {
            validateLp(s,lp);
            require(sameDualDomain(*lp.duals,search) && search.modelRevision==lp.modelRevision,
                    "search dual does not belong to current LP domain");
            requireDualKeys(*lp.duals,search);validateCutDuals(lp.cuts,search);
            if(!search.heuristicOnly)
                require(search.customers==lp.duals->customers && search.externalStarts==lp.duals->externalStarts
                        && search.branches==lp.duals->branches && search.cutDuals==lp.duals->cutDuals
                        && search.capacityDuals==lp.duals->capacityDuals,
                        "changed search values require a search-only marker");
            require(!search.heuristicOnly || lp.phase==RmpPhase::Cost,"Phase-I cannot use a search dual");
            require(p.heuristicOnly==search.heuristicOnly,"search dual/result purpose mismatch");
            require((p.level==PricingLevel::Light || p.level==PricingLevel::Heavy) && p.starts.empty(),
                    "heuristic search published exact evidence");
            require(p.direction==direction,"heuristic direction mismatch");
            require(p.status==PricingStatus::HeuristicFinished || p.status==PricingStatus::HeuristicLimit,
                    "invalid heuristic search status");
            require(p.stageId==lp.stageId && p.modelRevision==lp.modelRevision && p.phase==lp.phase
                    && p.context==lp.context && p.backend==backend && p.stamp==lp.stamp && p.cuts==lp.cuts,
                    "heuristic search context mismatch");
            std::set<std::pair<int,std::vector<int>>> seen;std::vector<PricedRoute> candidates;
            for(const auto& c:p.candidates) {
                require(c.reducedCost<RC_TOLERANCE && seen.emplace(c.route.startKey,c.route.customerSequence).second,
                        "invalid/duplicate search candidate");
                validateWitness(s,search,c);
                const auto rc=validateWitness(s,*lp.duals,c,false);
                if(rc<RC_TOLERANCE)candidates.push_back({c.route,c.cost,rc});
            }
            return candidates;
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
        std::string heuristicEscalationReason(bool earlyEnabled,PricingStatus status,
                                              std::size_t added,std::size_t productiveSoftLimits,std::size_t maximum) {
            require(status==PricingStatus::HeuristicFinished || status==PricingStatus::HeuristicLimit,
                    "escalation requires a checked heuristic result");
            if(!added)return "no-new-columns";
            if(!earlyEnabled && status==PricingStatus::HeuristicLimit)return "legacy-soft-limit";
            if(earlyEnabled && status==PricingStatus::HeuristicLimit && productiveSoftLimits>=maximum)
                return "productive-soft-limit-round-limit";
            return {};
        }
        // The node loop checks the immutable LP immediately after solveLp.
        static void validateExactOnCurrentLp(const StageProblem& s,const RmpLpResult& lp,
                                             const PricingResult& p,PricingBackend backend) {
            require(p.status==PricingStatus::Complete && p.level==PricingLevel::Exact && !p.heuristicOnly,"incomplete/heuristic pricing cannot supply a certificate");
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
                    continue; // Identical route, cost and rc to the independently checked witness above.
                }
                validateWitness(s,*lp.duals,r);
            }
            require(witnessed.size()==negative.size(),"negative minimum without candidate");
        }

        void validatePricingResult(const StageProblem& s,const RmpLpResult& lp,
                                   const PricingResult& p,PricingBackend backend) {
            validateLp(s,lp);
            validateExactOnCurrentLp(s,lp,p,backend);
        }

        void validateHeuristicResult(const StageProblem& s,const RmpLpResult& lp,const PricingResult& p,PricingBackend backend,PricingDirection direction) {
            validateLp(s,lp);
            require(!p.heuristicOnly,"search-only candidates require raw re-scoring");
            require((p.level==PricingLevel::Light||p.level==PricingLevel::Heavy) && p.starts.empty(),"heuristic published exact evidence");
            require(p.direction==direction,"heuristic direction mismatch");
            require(p.status==PricingStatus::HeuristicFinished||p.status==PricingStatus::HeuristicLimit,"invalid heuristic status");
            require(p.stageId==lp.stageId&&p.modelRevision==lp.modelRevision&&p.phase==lp.phase&&p.context==lp.context&&p.backend==backend&&p.stamp==lp.stamp&&p.cuts==lp.cuts,"heuristic context mismatch");
            std::set<std::pair<int,std::vector<int>>> seen;
            for(const auto& c:p.candidates){
                require(c.reducedCost<RC_TOLERANCE && seen.emplace(c.route.startKey,c.route.customerSequence).second,"invalid/duplicate heuristic column");
                validateWitness(s,*lp.duals,c);
            }
        }
        void validateHeuristicResult(const StageProblem& s,const RmpLpResult& lp,const PricingResult& p,PricingBackend backend) {
            validateHeuristicResult(s,lp,p,backend,PricingDirection::Forward);
        }
        static RootCgBound boundFromValidatedPricing(const StageProblem& s,const RmpLpResult& lp,const PricingResult& p) {
            require(!lp.softBoxActive,"softbox cannot supply a full-model bound");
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
            for(const auto& k:s.externalStarts)if(lp.duals->capacityDuals.contains(k.startKey)) {
                const double term=finite(k.remainingCapacity*lp.duals->capacityDuals.at(k.startKey));
                b.dualSum=finite(b.dualSum+term);absDualSum=finite(absDualSum+std::abs(term));
            }
            std::size_t pricedCuts=0;
            std::vector<double> incident(lp.cuts?s.customers.size()+1:0,0.);
            double absoluteCutRhs=0.,peakVisit=0.;
            if(lp.cuts)for(const auto& c:lp.cuts->definitions) {
                const double y=lp.duals->cutDuals.at(c.id);
                // Exactly zero contributes no rounding to either sum (IEEE x + 0).
                // Keep every nonzero price, including zero-RHS and sub-tolerance cuts.
                if(y==0.)continue;
                ++pricedCuts;
                // Cuts have no artificial variable; do NOT put 1-y into the Phase-I minimum.
                b.dualSum=finite(b.dualSum+finite(c.rhs*y));
                absoluteCutRhs=finite(absoluteCutRhs+std::abs(finite(c.rhs*y)));
                for(int j:c.customers) {
                    auto& amount=incident.at(j);
                    amount=finite(amount+std::abs(y));
                    peakVisit=std::max(peakVisit,amount);
                }
            }
            // Each internal RCC arc is charged on arrival. For Rank-1, each
            // base visit contributes < 1 before flooring: all segment carries,
            // including a join, are bounded by the number of base visits.
            // Every priced route has <= n visits, including ng repetitions.
            // Bound the two expressions (RHS sum and route RC) separately;
            // a zero-RHS cut still contributes to the latter.
            absDualSum=finite(absDualSum+std::max(absoluteCutRhs,finite(double(s.customers.size())*peakVisit)));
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
                b.rcRoundingGuard=finite(64*eps*(static_cast<double>(s.customers.size())+2+lp.duals->branches.size()+pricedCuts)*scale);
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
        RootCgBound computeBound(const StageProblem& s,const RmpLpResult& lp,const PricingResult& p) {
            validatePricingResult(s,lp,p,p.backend);
            return boundFromValidatedPricing(s,lp,p);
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

    bool NodeCgDetail::PoolMipSchedule::due(const PoolMipOptions& o,const PoolMipUsage& used,double remaining) const {
        if(!o.enabled || calls>=o.maxCallsPerNode || used.calls>=o.maxCallsPerStage ||
            remaining<=0 || o.timeLimitSeconds<=0 || used.seconds>=o.maxSecondsPerStage)return false;
        return calls==0 || (costLps>=lastCallLp && costLps-lastCallLp>=o.minLpInterval &&
            newColumns>=lastCallColumns && newColumns-lastCallColumns>=o.minNewColumns);
    }
    void NodeCgDetail::PoolMipSchedule::record() {
        ++calls;lastCallLp=costLps;lastCallColumns=newColumns;
    }

    static RootCgResult solveNode(const StageProblem& s,const BranchContext& context,const RootCgOptions& o,
                                  StageSolveSession* shared,const NodeState* node,
                                  DVRP_NodeSolver::Mode mode=DVRP_NodeSolver::Mode::Full) {
        const auto began=Clock::now();
        RootCgResult result; result.stageId=s.stageId; result.backend=o.pricing.backend;
        result.direction=o.pricing.direction;
        auto elapsed=[&]{return std::chrono::duration<double>(Clock::now()-began).count();};
        struct Meter {
            double& seconds;Clock::time_point start{Clock::now()};
            ~Meter(){seconds+=std::chrono::duration<double>(Clock::now()-start).count();}
        };
        auto remaining=[&] {
            const double left=RootCgDetail::remainingTime(o.timeLimitSeconds,elapsed());
            if (left<=0) throw Stop{RootCgStatus::TimeLimit,"root total time budget exhausted"};
            return left;
        };
        try {
            result.context=normalizeBranches(s,context);
            std::optional<double> stageUpperBound;
            if(o.stageIncumbent) {
                // A sibling's feasible solution is a valid stage UB, not a feasible
                // solution of this node. Never publish it as this node's incumbent.
                const auto verified=validateIntegerRoutes(s,BranchContext{},o.stageIncumbent->routes);
                require(verified.stageId==o.stageIncumbent->stageId &&
                    verified.routeCost==o.stageIncumbent->routeCost &&
                    verified.totalPlannedCost==o.stageIncumbent->totalPlannedCost,"altered stage incumbent");
                stageUpperBound=verified.routeCost;
            }
            nonnegative(o.timeLimitSeconds); nonnegative(o.rmp.timeLimitSeconds); nonnegative(o.pricing.timeLimitSeconds);
            nonnegative(o.absoluteGapTolerance); nonnegative(o.relativeGapTolerance);
            require(!o.exactMaxNegativeRoutesPerStart || *o.exactMaxNegativeRoutesPerStart>0,
                    "exactMaxNegativeRoutesPerStart must be positive when set");
            if(o.lpReuse.enabled) {
                require(std::isfinite(o.lpReuse.minReducedCost) && o.lpReuse.minReducedCost>=0,"invalid cleanup rc threshold");
                require(!o.lpReuse.cleanColumns || (o.lpReuse.cleanupEvery>0 && o.lpReuse.cleanupMinColumns>0 &&
                    o.lpReuse.maxColumnsRemoved>0),"invalid LP cleanup interval or count");
            }
            validateCutOptions(o.cuts);
            validatePoolMipOptions(o.poolMip);
            require(std::isfinite(o.stabilization.centerWeight) && o.stabilization.centerWeight>=0
                    && o.stabilization.centerWeight<1,"invalid stabilization center weight");
            require(!o.stabilization.enabled || o.stabilization.maxConsecutiveRounds>0,
                    "stabilization round limit must be positive");
            require(o.cuts.mode==CutMode::Off || result.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
            require(o.pricing.level==PricingLevel::Exact,"CG exact fallback must use Exact pricing options");
            require(o.pricing.direction==PricingDirection::Forward || o.pricing.direction==PricingDirection::Bidirectional,"unknown pricing direction");
            if(o.pricing.direction==PricingDirection::Bidirectional) {
                require(result.context.strategy!=BranchStrategy::RyanFoster,"RF + bidirectional pricing is not supported");
                require(std::isfinite(o.pricing.meetingFraction)&&o.pricing.meetingFraction>=0&&o.pricing.meetingFraction<=1,"invalid meeting fraction");
            }
            if(o.useHeuristicPricing){nonnegative(o.lightTimeLimitSeconds);nonnegative(o.heavyTimeLimitSeconds);
                require(!o.earlySupply.enabled || o.earlySupply.maxProductiveSoftLimitRoundsPerLevel>0,"productive soft-limit round limit must be positive");}
            require(o.pricing.backend==PricingBackend::PlainLabeling || o.pricing.backend==PricingBackend::BucketGraph,
                    "unknown pricing backend");
            require(o.pricing.backend!=PricingBackend::BucketGraph || o.pricing.bucketCount>0,"bucketCount must be positive");
            remaining();
            std::unique_ptr<StageSolveSession> local;
            if(!shared){local=std::make_unique<StageSolveSession>(s);shared=local.get();} remaining();
            result.data=shared->data();
            result.rootNode=(!node || node->depth==0) && result.context.decisions.empty();
            result.rootNgPreprocessStarted=o.ng.enabled && o.ng.adaptive.enabled && result.rootNode &&
                mode==DVRP_NodeSolver::Mode::Full && shared->beginRootNg();
            struct RootNgRun {
                StageSolveSession& session;RootCgResult& result;
                ~RootNgRun(){if(result.rootNgPreprocessStarted)session.finishRootNg(
                    result.status==RootCgStatus::LpConverged || result.status==RootCgStatus::IntegerGapClosed);}
            } rootNgRun{*shared,result};
            require(!o.rmp.ng,"CG owns ng domain; configure RootCgOptions.ng instead");
            require(!o.rmp.cuts,"CG owns cut state; use manualRccSets or NodeState.cuts");
            result.cuts=shared->withRccCuts(o.manualRccSets,node?node->cuts:nullptr);
            result.cutActivity=node?node->cutActivity:CutActivityState{};
            require(!result.cutActivity.cuts || result.cutActivity.cuts->data==shared->data(),"foreign cut activity history");
            result.cutStatistics.inherited=node && node->cuts?node->cuts->definitions.size():0;
            result.cutStatistics.active=result.cuts?result.cuts->definitions.size():0;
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
            if(o.ng.adaptive.enabled) {
                require(o.ng.enabled,"adaptive ng requires ng enabled");
                const auto& a=o.ng.adaptive;
                require(std::isfinite(a.softTimeFactor)&&std::isfinite(a.hardTimeFactor)&&
                    a.softTimeFactor>=0&&a.hardTimeFactor>=a.softTimeFactor&&
                    std::isfinite(a.tailOff)&&a.tailOff>=0&&a.tailOff<=1&&a.maxSupportRoutes>0,
                    "invalid adaptive ng schedule");
            }
            auto ro=o.rmp;ro.ng=result.ng;ro.cuts=result.cuts;
            ro.dualSimplex=o.lpReuse.enabled?o.lpReuse.dualSimplex:o.rmp.dualSimplex;
            std::unique_ptr<DVRP_RmpController> model;
            bool cloned=false;
            const bool trialTemplate=mode==DVRP_NodeSolver::Mode::HeuristicProbe && o.routeoptSchedule && !o.lpReuse.enabled;
            {
                Meter meter{result.lpReuse.modelSeconds};
                if(o.lpReuse.enabled)shared->limitCachedModel(o.lpReuse.maxCachedColumns);
                if(node && node->modelToken && (trialTemplate || (o.lpReuse.enabled && o.lpReuse.cloneParentModel))) {
                    ++result.lpReuse.cloneAttempts;bool restored=false;
                    const bool useBasis=!trialTemplate && o.lpReuse.inheritBasis;
                    model=shared->cloneCached(*node->modelToken,result.context,ro,node->seedRoutes,&restored,useBasis);
                    if(model){cloned=true;++result.lpReuse.clonedModels;
                        if(useBasis){++result.lpReuse.basisAttempts;
                            if(restored)++result.lpReuse.basisRestored;else ++result.lpReuse.basisRejected;}}
                    else ++result.lpReuse.cloneFallbacks;
                }
                if(!model){model=shared->makeRmp(result.context,ro);++result.lpReuse.coldBuilds;}
            }
            remaining();
            auto& pricing=shared->pricing();pricing.bindContext(result.context);pricing.bindNg(result.ng);pricing.bindCuts(result.cuts);remaining();
            {
                Meter meter{result.lpReuse.addColumnsSeconds};
                if(node){
                    if(!cloned) {
                        if(node->ng==result.ng)model->addRoutes(shared->seeds(*node));
                        else {auto seed=*node;seed.ng=result.ng;model->addRoutes(shared->seeds(seed));}
                    }
                    result.inheritedColumns=model->columns().size();remaining();
                }
                if (o.addInitialRoutes) { model->addInitialRoutes(true); remaining(); }
            }
            if(!cloned && o.lpReuse.enabled && o.lpReuse.inheritBasis && node && node->basis) {
                Meter meter{result.lpReuse.basisSeconds};++result.lpReuse.basisAttempts;
                if(model->restoreBasis(*node->basis))++result.lpReuse.basisRestored;
                else ++result.lpReuse.basisRejected;
            }
            remaining();
            auto registrationBegan=Clock::now();
            if(!o.routeoptColumnLifecycle)result.inheritableRoutes=shared->remember(model->columns());
            double initialRegistrationSeconds=std::chrono::duration<double>(Clock::now()-registrationBegan).count();
            std::size_t initialRegisteredColumns=o.routeoptColumnLifecycle?0:model->columns().size();
            auto remember=[&](RootCgIteration& log,bool exporting=false) {
                if(o.routeoptColumnLifecycle && !exporting)return;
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
            bool inspectedClosedRows=false;
            // RouteOpt callPricingAtBeg: the reduce/DSSR/augment preprocessing
            // belongs to the stage root, not to every new solveNode invocation.
            if(o.ng.adaptive.enabled && !result.rootNgPreprocessStarted) {
                ngProgress.reductionConsidered=true;ngProgress.ordinaryStopped=true;
            }
            NodeCgDetail::DualStabilizer stabilizer;
            NodeCgDetail::PoolMipSchedule poolSchedule;
            auto enterBox=[&](double previous) {
                NodeCgDetail::SoftBox state;
                state.previousNodeLp=previous;
                if(const auto ub=shared->upperBound())state.entryPrice=*ub;
                if(stageUpperBound)state.entryPrice=std::min(state.entryPrice,*stageUpperBound);
                return state;
            };
            auto box=enterBox(node?node->parentLpObjective.value_or(0.):0.);
            std::optional<double> previousCostObjective;
            bool refreshForCleanup=false;
            poolSchedule.newColumns=model->columns().size();
            auto level=o.useHeuristicPricing?PricingLevel::Light:PricingLevel::Exact;
            // cg.cpp: enter each pricing level with barrier, then reoptimize
            // by primal simplex after adding columns (dual after a repair row).
            auto costMethod=RmpLpMethod::Barrier;
            std::size_t productiveRounds=0,productiveSoftLimitRounds=0;
            bool deferredHeuristic=false;
            std::size_t costSolves=0,cleanupPasses=0;
            auto resetLevel=[&] {costMethod=RmpLpMethod::Barrier;level=o.useHeuristicPricing?PricingLevel::Light:PricingLevel::Exact;productiveRounds=productiveSoftLimitRounds=0;deferredHeuristic=false;stabilizer.reset();};
            auto advance=[&] {costMethod=RmpLpMethod::Barrier;level=level==PricingLevel::Light?PricingLevel::Heavy:PricingLevel::Exact;productiveRounds=productiveSoftLimitRounds=0;};
            // A new domain invalidates evidence, NOT necessarily the LP model.
            // RouteOpt updates rows/columns on the current model and reoptimizes.
            auto workReason=RootPricingWork::Initial;
            // A null keep list means only cut rows changed. The existing real
            // columns then survive in order; ng updates always supply a list.
            auto rebuild=[&](const std::vector<StageRoute>* keep,RootCgIteration& log) {
                box=enterBox(box.previousNodeLp);
                previousCostObjective.reset();
                refreshForCleanup=false;
                result.snapshot.reset();result.status=RootCgStatus::Error;
                bool cold=!o.inPlaceDomainUpdates;
                std::vector<StageRoute> fallback;
                {
                    Meter meter{result.lpReuse.modelSeconds};remaining();
                    // Reference to the vector object, not its elements. A failed
                    // row update may invalidate the solver but never erases routes.
                    const auto& oldColumns=model->columns();
                    if(!cold) {
                        try {
                            model->updateDomain(result.ng,result.cuts,!keep);
                            ++result.lpReuse.domainUpdates;log.domainUpdatedInPlace=true;
                        } catch(const std::bad_alloc&) {throw;}
                          catch(const std::exception& e) {
                            ++result.lpReuse.domainFallbacks;log.domainFallbackReason=e.what();cold=true;
                        }
                    }
                    if(cold) {
                        if(!keep) {
                            fallback.reserve(oldColumns.size());
                            for(const auto& c:oldColumns){remaining();fallback.push_back(c.route);}
                        }
                        model.reset();model=shared->makeRmp(result.context,ro);++result.lpReuse.coldBuilds;
                    }
                }
                {
                    Meter meter{result.lpReuse.addColumnsSeconds};
                    if(keep || cold)result.inheritableRoutes.clear();
                    if(keep) {
                        std::set<std::pair<int,std::vector<int>>> present;
                        for(const auto& c:model->columns())present.emplace(c.route.startKey,c.route.customerSequence);
                        std::vector<StageRoute> missing;
                        for(const auto& r:*keep)if(present.emplace(r.startKey,r.customerSequence).second)missing.push_back(r);
                        model->addRoutes(missing);
                    } else if(cold)model->addRoutes(fallback);
                    if(o.addInitialRoutes)model->addInitialRoutes(!keep && !cold);
                }
                remember(log);pricing.bindNg(result.ng);pricing.bindCuts(result.cuts);
                resetLevel();
                remaining();
            };
            double ngRoundBegan=elapsed();
            auto allRoutes=[&] {
                std::vector<StageRoute> routes;routes.reserve(model->columns().size());
                for(const auto& column:model->columns()){remaining();routes.push_back(column.route);}
                return routes;
            };
            auto saveNgTrial=[&](double objective,bool recovery) {
                ngProgress.saved=result.ng;ngProgress.savedRoutes=allRoutes();
                ngProgress.trialObjective=objective;ngProgress.recovering=recovery;
                ngProgress.trialStarted=elapsed();
                // The relative clock belongs to augmentation, not DSSR.
                // Hard stage, LP and pricing limits still apply throughout.
                ngProgress.trialDeadline=recovery && o.routeoptSchedule?
                    std::numeric_limits<double>::infinity():ngProgress.trialStarted+
                    o.ng.adaptive.hardTimeFactor*ngProgress.referenceSeconds;
            };
            auto rollbackNg=[&](RootCgIteration& log) {
                remaining(); // A hard stop is never converted into a recoverable soft stop.
                require(bool(ngProgress.saved),"ng rollback without checkpoint");
                log.ngDecision="rollback";
                log.ngPassSeconds=elapsed()-(ngProgress.recovering?ngRoundBegan:ngProgress.trialStarted);
                log.ngReferenceSeconds=ngProgress.referenceSeconds;
                auto restored=restoreNgState(*result.ng,*ngProgress.saved);
                auto keep=ngProgress.savedRoutes;
                for(const auto& column:model->columns()) {
                    remaining();if(ngRouteAllowed(column.route,*restored,result.context))keep.push_back(column.route);
                }
                result.ng=restored;ro.ng=restored;
                ngProgress.saved.reset();ngProgress.savedRoutes.clear();ngProgress.recovering=false;
                ngProgress.ordinaryStopped=true;ngProgress.previousBound.reset();
                workReason=RootPricingWork::NgRollback;
                ++result.ngRollbacks;log.ngRolledBack=true;log.action="rollback ng trial; rebuild and reprice saved domain";
                log.elapsedSeconds=elapsed();rebuild(&keep,log);ngRoundBegan=elapsed();
            };
            // Only ONE previous cutting round is kept. It owns a native model
            // snapshot and matching domain; no old dual/closure is reusable.
            std::unique_ptr<DVRP_RmpController> cutCheckpoint;
            std::shared_ptr<const NgState> cutCheckpointNg;
            std::shared_ptr<const CutState> cutCheckpointCuts;
            CutActivityState cutCheckpointActivity;
            std::map<int,Cuts::LmMemoryMode> checkpointModes;
            bool cutRepricing=false,cutConverted=false,branchGainRecorded=false,cutAwaitingValidation=false;
            double cutCheckpointObjective{};
            double cutPricingLimit=std::numeric_limits<double>::infinity();
            NodeCgDetail::Rank1SupportHistory cutSupportHistory;
            // Directional limits are trials, never fresh stage deadlines. Each
            // successful conversion removes only its own trial until the next batch.
            std::map<int,double> cutStartLimits;
            auto recoverCutRound=[&](RootCgIteration& log,bool forceRollback=false,
                                     std::optional<int> timedOutStart=std::nullopt) {
                if(!o.cuts.routeoptSchedule || !cutRepricing)return false;
                remaining();
                auto& modes=result.cutLoop.startModes;
                const bool independent=!modes.empty();
                const bool eligible=independent
                    ? timedOutStart && cutStartLimits.contains(*timedOutStart) &&
                        modes.at(*timedOutStart)==Cuts::LmMemoryMode::Node
                    : !cutConverted && result.cuts && std::any_of(result.cuts->definitions.begin(),result.cuts->definitions.end(),
                        [](const auto& c){return c.family==Cuts::CutFamily::LmSrc && c.memoryMode==Cuts::LmMemoryMode::Node;});
                if(eligible && !forceRollback) {
                    Cuts::SeparationBudget budget;
                    budget.deadline=Clock::now()+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(std::min(remaining(),1e8)));
                    budget.maxWork=std::numeric_limits<std::size_t>::max()/8;
                    std::shared_ptr<const CutState> converted;
                    try { converted=convertLmSrcHistoryToArc(result.data,result.cuts,cutSupportHistory,budget,timedOutStart); }
                    catch(const Cuts::SeparationStop& stop) {
                        if(stop.status==Cuts::SeparationStatus::TimeLimit)
                            throw Stop{RootCgStatus::TimeLimit,"cut memory conversion deadline"};
                        throw Stop{RootCgStatus::ResourceLimit,"cut memory conversion resource limit"};
                    }
                    if(converted!=result.cuts) {
                        NodeCgDetail::followCutBatch(result,result.cuts,converted,true);
                        result.cuts=converted;ro.cuts=converted;
                        if(independent) {
                            modes.at(*timedOutStart)=Cuts::LmMemoryMode::Arc;
                            result.cutLoop.refreshArcPhase();
                            cutStartLimits.erase(*timedOutStart);
                        } else {
                            result.cutLoop.arcMemory=true;
                            cutConverted=true;cutPricingLimit=std::numeric_limits<double>::infinity();
                        }
                        result.cutLoop.tailCounter=0;result.cutLoop.maxRepricingSeconds=0;
                        ++result.cutStatistics.arcConversions;
                        workReason=RootPricingWork::CutArc;
                        log.action="convert node cut memory to arc memory; retry current cut round";
                        if(independent)log.action+=" start="+std::to_string(*timedOutStart);
                        rebuild(nullptr,log);return true;
                    }
                    // No partial conversion: restore the last certified domain.
                }
                require(bool(cutCheckpoint),"cut repricing rollback without a model checkpoint");
                NodeCgDetail::followCutBatch(result,result.cuts,nullptr);
                model=std::move(cutCheckpoint);
                result.ng=cutCheckpointNg;result.cuts=cutCheckpointCuts;result.cutActivity=cutCheckpointActivity;
                if(!checkpointModes.empty()) {
                    result.cutLoop.startModes=checkpointModes;
                    result.cutLoop.refreshArcPhase();
                }
                ro.ng=result.ng;ro.cuts=result.cuts;
                result.snapshot.reset();result.inheritableRoutes.clear();result.status=RootCgStatus::Error;
                pricing.bindNg(result.ng);pricing.bindCuts(result.cuts);
                ngProgress.saved.reset();ngProgress.savedRoutes.clear();ngProgress.recovering=false;
                ngProgress.ordinaryStopped=true;ngProgress.reductionConsidered=true;
                result.cutLoop.stopped=true;result.cutStatistics.stopReason=CutStopReason::CutRoundRollback;
                ++result.cutStatistics.roundRollbacks;cutRepricing=false;
                cutAwaitingValidation=false;
                cutPricingLimit=std::numeric_limits<double>::infinity();
                cutStartLimits.clear();
                box={};box.initialized=true;resetLevel();level=PricingLevel::Exact;
                workReason=RootPricingWork::CutRollback;
                log.action="rollback difficult cut round; reoptimize and certify restored domain";
                return true;
            };
            std::optional<NodeCgDetail::RetirementReference> retirement;
            auto submitBatch=[&](const RmpLpResult& lp,RootCgIteration& log,Clock::time_point deadline,
                                 const NodeCgDetail::RetirementReference* prior=nullptr) {
                auto next=nextCuts(*shared,lp,model->columns(),o.cuts,deadline,result,
                                   o.absoluteGapTolerance,o.relativeGapTolerance,&cutSupportHistory,o.pricing.splitResource,prior);
                if(!next)return false;
                if(o.cuts.routeoptSchedule) {
                    inspectedClosedRows=false;
                    cutCheckpoint=model->checkpoint();cutCheckpointNg=result.ng;
                    cutCheckpointCuts=result.cuts;cutCheckpointActivity=result.cutActivity;
                    checkpointModes=result.cutLoop.startModes;
                    cutCheckpointObjective=*lp.objective;cutAwaitingValidation=true;
                    cutRepricing=true;cutConverted=false;
                    const bool nodeMemory=result.cutLoop.startModes.empty()
                        ? std::any_of(next->definitions.begin(),next->definitions.end(),
                            [](const auto& c){return c.family==Cuts::CutFamily::LmSrc && c.memoryMode==Cuts::LmMemoryMode::Node;})
                        : !result.cutLoop.arcMemory;
                    const bool hasLm=std::any_of(next->definitions.begin(),next->definitions.end(),
                        [](const auto& c){return c.family==Cuts::CutFamily::LmSrc;});
                    cutPricingLimit=!hasLm?std::numeric_limits<double>::infinity():
                        (nodeMemory && result.rootNode?o.cuts.nodeMemoryPricingSeconds:o.cuts.arcMemoryPricingSeconds);
                    cutStartLimits.clear();
                    if(hasLm)for(const auto& [key,memory]:result.cutLoop.startModes)
                        cutStartLimits.emplace(key,memory==Cuts::LmMemoryMode::Node && result.rootNode
                            ?o.cuts.nodeMemoryPricingSeconds:o.cuts.arcMemoryPricingSeconds);
                }
                // RouteOpt separates RCC as well in the Rank-1 phase. Ordinary
                // mode publishes exactly the last nonempty single-family batch.
                const bool rank1=o.cuts.routeoptSchedule
                    ?(o.cuts.mode==CutMode::LmSrc || (o.cuts.mode==CutMode::Both && result.cutLoop.rank1Phase))
                    :result.cutRounds.back().family==Cuts::CutFamily::LmSrc;
                workReason=rank1?RootPricingWork::CutRank1:RootPricingWork::CutRcc;
                log.action=prior?"commit cuts on reoptimized retirement LP":"commit cuts and rebuild Phase-I";
                log.elapsedSeconds=elapsed();
                result.cuts=next;ro.cuts=next;
                result.cutStatistics.active=std::max(result.cutStatistics.active,next->definitions.size());
                rebuild(nullptr,log);
                return true;
            };
            for (;;) {
                remaining();
                if(ngProgress.saved && elapsed()>=ngProgress.trialDeadline) {
                    rollbackNg(result.iterations.back());continue;
                }
                auto& rmp=*model;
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
                if(ngProgress.saved)log.lpTimeLimit=std::min(log.lpTimeLimit,std::max(0.,ngProgress.trialDeadline-elapsed()));
                // validateCuts solves the augmented LP with dual simplex before
                // cg.cpp starts its first pricing level with barrier.
                // Matrix inheritance affects initialization only, not the
                // RouteOpt validation, level changes or reoptimization methods.
                const bool validateRows=o.routeoptSchedule && cutAwaitingValidation;
                const auto requested=o.routeoptSchedule
                    ?(validateRows?RmpLpMethod::Dual:costMethod):RmpLpMethod::Configured;
                const bool refreshing=std::exchange(refreshForCleanup,false) && requested==RmpLpMethod::Primal;
                const auto lp=rmp.solveLp(log.lpTimeLimit,requested);
                if(lp.phase==RmpPhase::Cost) {
                    log.requestedLpMethod=requested;
                    costMethod=RmpLpMethod::Primal;
                }
                log.phase=lp.phase; log.modelRevision=lp.modelRevision; log.lpStatus=lp.status;
                log.lpSeconds=lp.solveSeconds; log.objective=lp.objective; log.artificialSum=lp.artificialSum;
                log.softBoxActive=lp.softBoxActive;log.softBoxMass=lp.softBoxMass;log.relaxedCapacity=lp.relaxCapacity;
                log.rmpData=lp.dataStatistics;
                if (lp.status==RmpLpStatus::OptimalRmp) {
                    validateLp(s,lp);log.ngBranchRows=lp.duals->branches.size();
                    require(lp.context==result.context,"LP belongs to another node");
                    require(lp.lambda.size()==rmp.columns().size(),"LP/column snapshot size mismatch");
                    const auto integerBegin=Clock::now();
                    if(auto witness=captureLpIntegerWitness(s,result.context,lp,rmp.columns(),o.routeoptSchedule)) {
                        log.integerRouteCost=witness->routeCost;
                        if(!result.incumbent || witness->routeCost<result.incumbent->routeCost) {
                            result.incumbent=std::move(witness);
                            if(!result.firstIntegerSeconds)result.firstIntegerSeconds=elapsed();
                            log.integerImproved=true;
                            shared->publishIncumbent(*result.incumbent,result.data.get());
                        }
                    }
                    log.integerCheckSeconds=std::chrono::duration<double>(Clock::now()-integerBegin).count();
                    const auto snapshotBegin=Clock::now();
                    log.copiedSnapshotColumns=RootCgDetail::updateSnapshot(result.snapshot,lp,rmp.columns());
                    result.stamp=lp.stamp; // Published node result and its owned snapshot identify the same model/domain.
                    log.snapshotSeconds=std::chrono::duration<double>(Clock::now()-snapshotBegin).count();
                }
                remaining();
                if(lp.status==RmpLpStatus::TimeLimit && ngProgress.saved) {
                    rollbackNg(log);continue;
                }
                if (lp.status!=RmpLpStatus::OptimalRmp)
                    throw Stop{lp.status==RmpLpStatus::TimeLimit?RootCgStatus::TimeLimit:RootCgStatus::Error,lp.message};
                // Only the very first LP after retirement can use this scheduling
                // reference. A phase change, repair, cleanup or interruption
                // unconditionally loses the shortcut, never a pricing proof.
                const auto afterRetirement=std::exchange(retirement,std::nullopt);
                if(lp.phase==RmpPhase::Feasibility && box.initialized) {
                    // Cleanup during perturbation may have lost feasibility.
                    // Finish this domain without restarting the same perturbation.
                    box.checkHeavy=box.afterRemoval=false;
                    resetLevel();level=PricingLevel::Exact;
                }
                if (lp.phase==RmpPhase::Feasibility && *lp.artificialSum<=TOLERANCE) {
                    log.action="enter cost phase"; rmp.enterCostPhase();
                    resetLevel();
                    log.elapsedSeconds=elapsed(); remaining(); continue;
                }
                if(box.checkHeavy) {
                    // HEAVY ran out of useful columns. It may just have changed
                    // the prices, so decide with this freshly optimized primal.
                    require(lp.softBoxActive,"missing perturbations on HEAVY recheck");
                    box.checkHeavy=false;
                    const bool used=lp.maxSoftBoxValue>TOLERANCE;
                    if(used)box.gamma/=10.;
                    if(used && box.gamma>=1e-4) {
                        rmp.shrinkSoftBox();
                        log.action="shrink RouteOpt softbox; repeat HEAVY";
                    } else {
                        rmp.clearSoftBox();
                        log.action="clear softbox; reoptimize unperturbed RMP";
                        box.afterRemoval=!used;
                    }
                    log.elapsedSeconds=elapsed();continue;
                }
                if(box.afterRemoval) {
                    require(!lp.softBoxActive,"perturbations survived removal");
                    box.afterRemoval=false;advance();
                    log.action="begin EXACT after unperturbed reoptimization";
                    log.elapsedSeconds=elapsed();continue;
                }
                const bool alignedCleanup=o.routeoptSchedule;
                const bool initializingBox=alignedCleanup && o.softBox && o.useHeuristicPricing && !box.initialized;
                if(lp.phase==RmpPhase::Cost && o.routeoptColumnLifecycle && !validateRows && !initializingBox) {
                    // cg.cpp starts each level against the last node value, not
                    // against a transient validation/softbox or previous-level LP.
                    if(requested==RmpLpMethod::Barrier)previousCostObjective=box.previousNodeLp;
                    // RouteOpt optimize_lp_one_iter.cpp: after objective change,
                    // a large model is repeatedly cleaned by rc quantile. Keep
                    // the same pricing level/softbox center and reoptimize; a
                    // deleted LP column is NEVER a permanent pricing exclusion.
                    const bool changed=previousCostObjective &&
                        std::abs(*previousCostObjective-*lp.objective)>std::max(TOLERANCE*std::abs(*lp.objective),TOLERANCE);
                    previousCostObjective=*lp.objective;
                    if((changed || refreshing) && rmp.routeOptColumnCount()>10000) {
                        // rm_cols.cpp reoptimizes before reading the raw reduced
                        // costs. Account for this solve in the normal budget/log.
                        if(alignedCleanup && !refreshing) {
                            refreshForCleanup=true;costMethod=RmpLpMethod::Primal;
                            log.action="refresh cleanup reduced costs with primal simplex";
                            log.elapsedSeconds=elapsed();remaining();continue;
                        }
                        std::size_t removed=0;
                        {Meter meter{result.lpReuse.cleanupSeconds};++result.lpReuse.cleanupCalls;
                         removed=rmp.cleanColumnsRouteOpt(lp);}
                        if(removed) {
                            result.lpReuse.removedColumns+=removed;
                            log.removedColumns=removed;
                            result.snapshot.reset();result.inheritableRoutes.clear();result.status=RootCgStatus::Error;
                            log.columnsAfter=rmp.columns().size();
                            log.action="RouteOpt rc-quantile cleanup; reoptimize same pricing level";
                            log.elapsedSeconds=elapsed();remaining();continue;
                        }
                    }
                }
                if(lp.phase==RmpPhase::Cost && cutAwaitingValidation && !lp.softBoxActive) {
                    cutAwaitingValidation=false;
                    const double ratio=result.cutLoop.arcMemory?.1:.2;
                    if(result.cutLoop.rank1Phase && result.cutLoop.branchImprovement>TOLERANCE &&
                        *lp.objective-cutCheckpointObjective<ratio*result.cutLoop.branchImprovement) {
                        recoverCutRound(log,true);
                        log.action="reject weak cut batch against branching reference; re-certify checkpoint";continue;
                    }
                    // BbNode::validateCuts removes newly added slack rows before
                    // expensive pricing. Do not apply this to required capacity rows.
                    std::vector<Cuts::CutId> slack;
                    if(result.cuts)for(const auto& cut:result.cuts->definitions) {
                        const bool existed=cutCheckpointCuts && std::any_of(cutCheckpointCuts->definitions.begin(),cutCheckpointCuts->definitions.end(),
                            [&](const auto& old){return old.id==cut.id;});
                        if(existed || cut.requiredForFeasibility)continue;
                        long double lhs=0;
                        for(std::size_t i=0;i<lp.lambda.size();++i)if(lp.lambda[i]!=0) {
                            remaining();std::vector<int> local;
                            for(int id:rmp.columns()[i].route.customerSequence)local.push_back(result.data->index.at(id));
                            lhs+=static_cast<long double>(lp.lambda[i])*cutCoefficient(cut,local,rmp.columns()[i].route.startKey);
                        }
                        if(cut.rhs-lhs>TOLERANCE)slack.push_back(cut.id);
                    }
                    if(!slack.empty()) {
                        auto pruned=removeCuts(result.data,result.cuts,slack);
                        NodeCgDetail::followCutBatch(result,result.cuts,pruned);
                        result.cuts=pruned;ro.cuts=pruned;
                        log.action="drop new slack cuts before repricing";rebuild(nullptr,log);continue;
                    }
                    if(validateRows) {
                        costMethod=RmpLpMethod::Barrier;
                        log.action="validate new cuts; reoptimize pricing entry";
                        log.elapsedSeconds=elapsed();continue;
                    }
                }
                if(lp.phase==RmpPhase::Cost && o.softBox && o.useHeuristicPricing && !box.initialized) {
                    box.start(rmp,lp);
                    costMethod=RmpLpMethod::Barrier;
                    log.action="initialize RouteOpt softbox";log.elapsedSeconds=elapsed();continue;
                }
                // SINGLE_RESOURCE is an LP relaxation. Repair an integer origin
                // overload with the same capacity-RCC separation principle as
                // RouteOpt. External overloads are excluded by their own rows.
                const bool noPerturbation=!lp.softBoxActive ||
                    (o.routeoptSchedule && mode==DVRP_NodeSolver::Mode::Full && lp.maxSoftBoxValue<TOLERANCE);
                // processCGTesting fixes the parent's rows. A capacity-relaxed
                // integer proposal must still pass the physical witness check;
                // only full solving may repair such a route with a new RCC.
                const bool fixedTrialRows=o.routeoptSchedule && mode==DVRP_NodeSolver::Mode::HeuristicProbe;
                if(lp.phase==RmpPhase::Cost && lp.relaxCapacity && noPerturbation && !fixedTrialRows) {
                    bool integral=true;
                    for(double x:lp.lambda)if(std::abs(x)>TOLERANCE && std::abs(x-1)>TOLERANCE)integral=false;
                    std::vector<std::vector<int>> overloaded;
                    if(integral)for(std::size_t j=0;j<lp.lambda.size();++j)if(lp.lambda[j]>1-TOLERANCE) {
                        const auto& route=rmp.columns()[j].route;if(route.startKey)continue;
                        double load=0;for(int id:route.customerSequence)load+=result.data->stage.customers.at(result.data->index.at(id)-1).demand;
                        if(load>s.originStart.remainingCapacity+TOLERANCE)overloaded.push_back(route.customerSequence);
                    }
                    if(!overloaded.empty()) {
                        const auto old=result.cuts?result.cuts->definitions.size():0;
                        result.cuts=shared->withRccCuts(overloaded,result.cuts);
                        auto pinned=std::make_shared<CutState>(*result.cuts);
                        for(std::size_t i=old;i<pinned->definitions.size();++i)pinned->definitions[i].requiredForFeasibility=true;
                        NodeCgDetail::followCutBatch(result,lp.cuts,pinned);
                        result.cuts=std::move(pinned);ro.cuts=result.cuts;
                        require(result.cuts->definitions.size()>old,"capacity repair made no progress");
                        result.cutStatistics.newRcc+=result.cuts->definitions.size()-old;
                        workReason=RootPricingWork::CapacityRepair;
                        log.action="repair integer capacity violation with RCC";rebuild(nullptr,log);costMethod=RmpLpMethod::Dual;continue;
                    }
                }
                if(lp.phase==RmpPhase::Cost && !lp.softBoxActive && *lp.artificialSum<=TOLERANCE) {
                    ++costSolves;
                    if(!o.routeoptColumnLifecycle && o.lpReuse.enabled && o.lpReuse.cleanColumns && cleanupPasses<o.lpReuse.maxCleanupPasses &&
                       costSolves%o.lpReuse.cleanupEvery==0 && rmp.columns().size()>=o.lpReuse.cleanupMinColumns) {
                        std::size_t removed=0;
                        {Meter meter{result.lpReuse.cleanupSeconds};++result.lpReuse.cleanupCalls;
                         removed=rmp.cleanColumns(lp,o.lpReuse.minReducedCost,o.lpReuse.maxColumnsRemoved);}
                        if(removed) {
                            ++cleanupPasses;result.lpReuse.removedColumns+=removed;
                            log.removedColumns=removed;
                            // Dense real IDs have changed. Neither LP vectors nor append-prefix mappings survive.
                            result.snapshot.reset();result.inheritableRoutes.clear();result.status=RootCgStatus::Error;
                            remember(log);resetLevel();log.columnsAfter=rmp.columns().size();
                            log.action="clean zero nonbasic columns; reoptimize and reprice";
                            log.elapsedSeconds=elapsed();remaining();continue;
                        }
                    }
                    ++poolSchedule.costLps;
                    auto& usage=shared->poolMipUsage();
                    // A01 already supplies this LP's integer proposal; avoid solving it again.
                    if(!log.integerRouteCost && !rmp.columns().empty() && poolSchedule.due(o.poolMip,usage,remaining())) {
                        const double allowance=std::min({o.poolMip.timeLimitSeconds,
                            o.poolMip.maxSecondsPerStage-usage.seconds,remaining()});
                        poolSchedule.record();++usage.calls;
                        log.poolMip=solvePoolMip(s,result.context,rmp.columns(),o.poolMip,allowance);
                        usage.seconds+=log.poolMip->seconds;
                        if(log.poolMip->witness) {
                            log.poolMipWitnessFound=true;log.poolMipFoundSeconds=elapsed();
                            if(!result.incumbent || log.poolMip->witness->routeCost<result.incumbent->routeCost) {
                                result.incumbent=std::move(log.poolMip->witness);
                                if(!result.firstIntegerSeconds)result.firstIntegerSeconds=elapsed();
                                log.poolMipImproved=true;
                                shared->publishIncumbent(*result.incumbent,result.data.get());
                            }
                            log.poolMip->witness.reset(); // Logs never own another full copy of the solution.
                        }
                        // Pool optimality/infeasibility is NEVER consumed here as a node proof.
                        // A cooperative hard stop preserves the already verified incumbent above.
                        remaining();
                    }
                }
                if(afterRetirement && lp.phase==RmpPhase::Cost && !lp.softBoxActive &&
                   *lp.artificialSum<=TOLERANCE && !log.integerRouteCost && lp.cuts==afterRetirement->reduced) {
                    // callPricing -> findNonActiveCuts -> dual reopt -> cutting.
                    // An unbranchable ng solution must first return to mandatory
                    // refinement on a freshly priced domain.
                    const bool maySeparate=!result.ng || !node || result.context.strategy==BranchStrategy::None ||
                        NodeCgDetail::selectionForSnapshot(s,*result.snapshot).status==BranchSelectionStatus::CandidateFound;
                    if(maySeparate) {
                        const auto deadline=Clock::now()+std::chrono::duration_cast<Clock::duration>(
                            std::chrono::duration<double>(std::min(remaining(),1e8)));
                        if(submitBatch(lp,log,deadline,&*afterRetirement))continue;
                    }
                }
                if(mode==DVRP_NodeSolver::Mode::HeuristicProbe && level==PricingLevel::Exact)
                    throw Stop{RootCgStatus::HeuristicProbeFinished,"branch heuristic probe stopped before EXACT; no closure proof"};
                auto po=o.pricing; po.timeLimitSeconds=std::min(po.timeLimitSeconds,remaining());
                // callPricingAtBeg: use the initial traversal until root closure.
                // DSSR, later rounds and inherited probes use the post-root order.
                po.orderByBucketArcs=o.routeoptSchedule && po.routeoptSupply &&
                    o.ng.adaptive.enabled && ngProgress.reductionConsidered;
                // The orchestration boundary accepts witnesses, never an unchecked
                // numeric UB from PricingOptions. Both values exclude fixed cost.
                po.incumbentRouteCost=stageUpperBound;
                if(const auto upper=shared->upperBound();upper && (!po.incumbentRouteCost || *upper<*po.incumbentRouteCost))
                    po.incumbentRouteCost=upper;
                if(result.incumbent && (!po.incumbentRouteCost || result.incumbent->routeCost<*po.incumbentRouteCost))
                    po.incumbentRouteCost=result.incumbent->routeCost;
                log.pricingWork=workReason;
                po.level=level;log.pricingLevel=level;
                if(level==PricingLevel::Exact && o.exactMaxNegativeRoutesPerStart)
                    po.maxNegativeRoutesPerStart=*o.exactMaxNegativeRoutesPerStart;
                po.heuristicEarlySupply=o.earlySupply.enabled && o.earlySupply.stopAfterBatch && level!=PricingLevel::Exact;
                if(level!=PricingLevel::Exact){po.heuristicTimeLimitSeconds=level==PricingLevel::Light?o.lightTimeLimitSeconds:o.heavyTimeLimitSeconds;
                    po.heuristicMaxLabels=level==PricingLevel::Light?o.lightMaxLabels:o.heavyMaxLabels;}
                log.pricingTimeLimit=po.timeLimitSeconds;
                std::optional<RmpDuals> searchDual;
                if(o.stabilization.enabled) {
                    const auto begin=Clock::now();
                    searchDual=stabilizer.prepare(*lp.duals,level,o.stabilization);
                    log.stabilizedPricing=searchDual->heuristicOnly;
                    log.stabilizationSeconds+=std::chrono::duration<double>(Clock::now()-begin).count();
                }
                // Mixing is part of the same node deadline, never a fresh budget.
                po.timeLimitSeconds=std::min(po.timeLimitSeconds,remaining());
                po.cutDirectionSeconds.reset();
                po.cutDirectionByStart.clear();
                if(level==PricingLevel::Exact && cutRepricing && std::isfinite(cutPricingLimit)) {
                    if(o.routeoptSchedule && po.direction==PricingDirection::Bidirectional &&
                       po.backend==PricingBackend::BucketGraph) {
                        if(result.cutLoop.startModes.empty())po.cutDirectionSeconds=cutPricingLimit;
                        else po.cutDirectionByStart=cutStartLimits;
                    } else po.timeLimitSeconds=std::min(po.timeLimitSeconds,cutPricingLimit);
                }
                if(ngProgress.saved)po.timeLimitSeconds=std::min(po.timeLimitSeconds,std::max(0.,ngProgress.trialDeadline-elapsed()));
                log.pricingTimeLimit=po.timeLimitSeconds;
                log.pricingStartedSeconds=elapsed();
                log.pricingBatchSize=po.maxNegativeRoutesPerStart;
                if(level==PricingLevel::Exact && !result.firstExactSeconds)result.firstExactSeconds=log.pricingStartedSeconds;
                const auto p=pricing.price(searchDual?*searchDual:*lp.duals,po);
                log.pricingStatus=p.status; log.pricingSeconds=p.seconds;
                log.pricingDirection=p.direction;
                require(p.direction==effectivePricingDirection(lp.phase,po),"actual pricing direction mismatch");
                log.pricingStatistics=p.statistics;
                remaining();
                if(p.status==PricingStatus::TimeLimit && ngProgress.saved) {
                    rollbackNg(log);continue;
                }
                if(p.status==PricingStatus::TimeLimit && recoverCutRound(log,false,p.cutTimedOutStart))continue;
                if(level!=PricingLevel::Exact && (p.status==PricingStatus::HeuristicFinished||p.status==PricingStatus::HeuristicLimit)) {
                    log.heuristicCandidates=p.candidates.size();
                    std::vector<PricedRoute> rescored;
                    if(p.heuristicOnly) {
                        const auto begin=Clock::now();
                        rescored=NodeCgDetail::validatedSearchCandidates(s,lp,*searchDual,p,o.pricing.backend,effectivePricingDirection(lp.phase,po));
                        log.stabilizationRejectedCandidates=p.candidates.size()-rescored.size();
                        log.stabilizationSeconds+=std::chrono::duration<double>(Clock::now()-begin).count();
                    } else RootCgDetail::validateHeuristicResult(s,lp,p,o.pricing.backend,effectivePricingDirection(lp.phase,po));
                    remaining();
                    const auto& candidates=p.heuristicOnly?rescored:p.candidates;
                    std::vector<StageRoute> routes;for(const auto& c:candidates)routes.push_back(c.route);
                    std::vector<std::size_t> ids;
                    {Meter meter{result.lpReuse.addColumnsSeconds};ids=rmp.addRoutes(routes);}
                    log.columnsAfter=rmp.columns().size();log.addedColumns=log.columnsAfter-log.columnsBefore;
                    poolSchedule.newColumns+=log.addedColumns;
                    require(ids.size()==candidates.size(),"heuristic column ID count mismatch");
                    for(std::size_t i=0;i<ids.size();++i)require(near(rmp.columns().at(ids[i]).cost,candidates[i].cost),"heuristic column cost mismatch");
                    remember(log);
                    if(searchDual && stabilizer.observe(*lp.duals,*searchDual,log.addedColumns)) {
                        log.stabilizationRawRetry=true;
                        log.heuristicProductiveRounds=productiveRounds;
                        log.heuristicProductiveSoftLimitRounds=productiveSoftLimitRounds;
                        log.action="retry same heuristic level with original dual (no proof)";
                        log.elapsedSeconds=elapsed();remaining();continue;
                    }
                    if(log.addedColumns && o.earlySupply.enabled) {
                        ++productiveRounds;
                        if(p.status==PricingStatus::HeuristicLimit)++productiveSoftLimitRounds;
                    }
                    log.heuristicProductiveRounds=productiveRounds;
                    log.heuristicProductiveSoftLimitRounds=productiveSoftLimitRounds;
                    if(o.routeoptSchedule) {
                        if(!log.addedColumns)log.heuristicEscalationReason="no-new-columns";
                        else if(mode==DVRP_NodeSolver::Mode::HeuristicProbe &&
                                rmp.routeOptColumnCount()>(level==PricingLevel::Light?15000u:20000u))
                            log.heuristicEscalationReason="RouteOpt-LP-column-threshold";
                    } else log.heuristicEscalationReason=RootCgDetail::heuristicEscalationReason(o.earlySupply.enabled,p.status,
                        log.addedColumns,productiveSoftLimitRounds,o.earlySupply.maxProductiveSoftLimitRoundsPerLevel);
                    // A soft quota interrupts a still productive search; it is
                    // not evidence that this level has exhausted useful columns.
                    // Natural no-progress does not create this deferred cycle.
                    if(o.earlySupply.restartAfterExact && lp.phase==RmpPhase::Cost &&
                       mode==DVRP_NodeSolver::Mode::Full &&
                       log.heuristicEscalationReason=="productive-soft-limit-round-limit")deferredHeuristic=true;
                    if(lp.softBoxActive) {
                        double minimum=0;
                        for(const auto& c:candidates)minimum=std::min(minimum,c.reducedCost);
                        box.afterPricing(rmp,lp,log.addedColumns!=0,
                            double(s.customers.size()+1)/shared->averageRouteLength()*minimum);
                    }
                    if(!log.heuristicEscalationReason.empty() && level==PricingLevel::Heavy && lp.softBoxActive) {
                        box.checkHeavy=true;
                        log.action="reoptimize before checking HEAVY perturbations";
                    } else if(!log.heuristicEscalationReason.empty()) {
                        box.improved=false;advance();log.action="advance pricing level (no proof)";
                    } else log.action="add heuristic columns (no proof)";
                    log.elapsedSeconds=elapsed();remaining();continue;
                }
                if (const auto stop=RootCgDetail::classifyPricingStatus(p.status)) throw Stop{*stop,p.message};
                RootCgDetail::validateExactOnCurrentLp(s,lp,p,o.pricing.backend);
                for (const auto& k:p.starts) log.minimumReducedCosts.emplace(k.startKey,k.minimumReducedCost);
                auto bound=RootCgDetail::boundFromValidatedPricing(s,lp,p);
                log.bound=bound;result.snapshot->bound=bound;
                if(bound.phase==RmpPhase::Cost) {
                    const double integerBound=o.routeoptSchedule && mode==DVRP_NodeSolver::Mode::Full
                        ?bound.integerRouteLowerBound(s):bound.lowerBound;
                    result.retainedLowerBound=std::max(result.retainedLowerBound.value_or(0),integerBound);
                }
                auto upper=shared->upperBound();
                if(stageUpperBound && (!upper || *stageUpperBound<*upper))upper=stageUpperBound;
                if(o.routeoptSchedule && mode==DVRP_NodeSolver::Mode::Full && bound.phase==RmpPhase::Cost && upper &&
                   *result.retainedLowerBound>=*upper-(o.absoluteGapTolerance+o.relativeGapTolerance*std::max(1.,*upper))) {
                    result.pruningUpperBound=upper;
                    result.status=RootCgStatus::IntegerGapClosed;
                    result.message="integer gap closed by full pricing bound and physical witness; LP closure not claimed";
                    log.action=result.message;log.elapsedSeconds=elapsed();remaining();break;
                }
                remaining();
                if (!p.candidates.empty()) {
                    std::vector<StageRoute> routes;
                    for (const auto& c:p.candidates) routes.push_back(c.route);
                    std::vector<std::size_t> ids;
                    {Meter meter{result.lpReuse.addColumnsSeconds};ids=rmp.addRoutes(routes);}
                    log.columnsAfter=rmp.columns().size(); log.addedColumns=log.columnsAfter-log.columnsBefore;
                    poolSchedule.newColumns+=log.addedColumns;
                    RootCgDetail::requireColumnProgress(log.columnsBefore,log.columnsAfter);
                    require(ids.size()==p.candidates.size(),"added column ID count mismatch");
                    for (std::size_t i=0;i<ids.size();++i)
                        require(near(rmp.columns().at(ids[i]).cost,p.candidates[i].cost),"RMP/pricing column cost mismatch");
                    remember(log);
                    // Only a complete EXACT call with actual new model columns
                    // consumes the deferred cycle. Stops and no-negative proofs
                    // never enter here; Phase/domain rebuilds clear it separately.
                    if(deferredHeuristic) {
                        remaining();resetLevel();
                        log.heuristicRestartedAfterExact=true;
                        log.heuristicRestartReason="productive-soft-limit-deferred";
                        log.action="add exact columns; restart quota-deferred heuristics";
                    } else log.action="add columns";
                    log.elapsedSeconds=elapsed(); remaining(); continue;
                }
                result.status=RootCgDetail::classifyBound(lp,bound,o.absoluteGapTolerance,o.relativeGapTolerance);
                if(result.status==RootCgStatus::LpConverged) {
                    box.previousNodeLp=*lp.objective;
                    if(mode==DVRP_NodeSolver::Mode::Full && o.routeoptSchedule)
                        shared->observeRouteLength(rmp.columns());
                }
                result.message=result.status==RootCgStatus::LpConverged?"root LP gap closed (not an integer solution)":
                    result.status==RootCgStatus::LpInfeasible?"positive full Phase-I lower bound: real-route LP infeasible":
                    "complete pricing, but numerical bound does not certify termination";
                if(result.ng && result.status==RootCgStatus::LpConverged) {
                    if(o.ng.adaptive.enabled && mode==DVRP_NodeSolver::Mode::Full) {
                        const auto& adaptive=o.ng.adaptive;
                        const double closedObjective=*lp.objective;
                        const double gapTolerance=o.absoluteGapTolerance+o.relativeGapTolerance*std::max(1.,std::abs(closedObjective));
                        if(ngProgress.saved) {
                            if(elapsed()>=ngProgress.trialDeadline) {rollbackNg(log);continue;}
                            if(ngProgress.recovering) {
                                log.ngPassSeconds=elapsed()-ngRoundBegan;
                                if(o.routeoptSchedule)ngProgress.observeDssrPass(std::max(.001,log.ngPassSeconds));
                                log.ngReferenceSeconds=ngProgress.referenceSeconds;
                                log.ngDecision="recover_more";
                            }
                            if(ngProgress.recovering && closedObjective+gapTolerance<ngProgress.trialObjective) {
                                log.ngRecovery=true;
                                std::vector<std::size_t> repeated;
                                for(std::size_t j=0;j<lp.lambda.size();++j)
                                    if(lp.lambda[j]>0&&hasRepeatedCustomers(rmp.columns()[j].route))repeated.push_back(j);
                                log.ngPositiveRepeatedColumns=repeated.size();
                                std::stable_sort(repeated.begin(),repeated.end(),[&](auto a,auto b){return lp.lambda[a]>lp.lambda[b];});
                                std::vector<StageRoute> support;
                                for(auto j:repeated){remaining();support.push_back(rmp.columns()[j].route);
                                    if(support.size()>=adaptive.maxSupportRoutes)break;}
                                auto next=ngProgress.recoveryRounds<adaptive.maxRecoveryRounds
                                    ?strengthenNgSupport(*result.ng,support,s.customers.size(),adaptive.maxCycleLength):nullptr;
                                if(!next){rollbackNg(log);continue;}
                                std::vector<StageRoute> keep;
                                for(const auto& col:rmp.columns()){remaining();if(ngRouteAllowed(col.route,*next,result.context))keep.push_back(col.route);else ++result.ngFilteredColumns;}
                                ++ngProgress.recoveryRounds;++result.ngRecoveryRounds;
                                workReason=RootPricingWork::NgRecovery;
                                result.ng=next;ro.ng=next;log.action="recover pre-reduction ng LP target";
                                log.elapsedSeconds=elapsed();rebuild(&keep,log);ngRoundBegan=elapsed();continue;
                            }
                            const double duration=elapsed()-ngProgress.trialStarted;
                            if(ngProgress.recovering) {
                                if(!o.routeoptSchedule)ngProgress.referenceSeconds=std::max(ngProgress.referenceSeconds,duration);
                                log.ngDecision="recovered";log.ngReferenceSeconds=ngProgress.referenceSeconds;
                            } else {
                                const double gain=std::max(0.,closedObjective-ngProgress.trialObjective)/std::max(1.,std::abs(closedObjective));
                                log.ngPassSeconds=duration;log.ngReferenceSeconds=ngProgress.referenceSeconds;
                                const bool timed=duration>adaptive.softTimeFactor*ngProgress.referenceSeconds;
                                const bool tail=gain<ngProgress.bestRelativeGain*adaptive.tailOff;
                                const bool small=gain<=o.ng.minimumRelativeImprovement;
                                if(timed || tail || small)ngProgress.ordinaryStopped=true;
                                log.ngDecision=timed?"soft_time":tail?"tail_off":small?"small_gain":"strengthened";
                                ngProgress.bestRelativeGain=std::max(ngProgress.bestRelativeGain,gain);
                            }
                            ngProgress.saved.reset();ngProgress.savedRoutes.clear();ngProgress.recovering=false;
                        }
                        if(!ngProgress.reductionConsidered) {
                            ngProgress.reductionConsidered=true;
                            ngProgress.referenceSeconds=std::max(0.001,elapsed()-ngRoundBegan);
                            // Do not spend a reduction round after an independently verified integer closure.
                            const bool integerClosed=result.incumbent && bound.lowerBound>=result.incumbent->routeCost-gapTolerance;
                            if(!integerClosed) {
                                auto routes=allRoutes();auto reduced=reduceNgBySupport(*result.ng,routes,lp.lambda);
                                if(reduced) {
                                    saveNgTrial(closedObjective,true);
                                    for(std::size_t i=0;i<reduced->neighborhoods.size();++i)
                                        result.ngMemoryEntriesRemoved+=result.ng->neighborhoods[i].count()-reduced->neighborhoods[i].count();
                                    result.ng=reduced;ro.ng=reduced;++result.ngReductions;log.ngMemoryReduced=true;
                                    workReason=RootPricingWork::NgRecovery;
                                    log.action="reduce ng by LP support; recover prior LP target";
                                    log.elapsedSeconds=elapsed();rebuild(&routes,log);ngRoundBegan=elapsed();continue;
                                }
                            }
                        }
                    }
                    const auto refinement=NodeCgDetail::nextNg(s,node,o,lp,bound,rmp.columns(),result,log,ngProgress,elapsed,remaining);
                    const auto& next=refinement.state;const bool mandatory=refinement.mandatory;
                    if(next) {
                        if(o.ng.adaptive.enabled && !mandatory && mode==DVRP_NodeSolver::Mode::Full)
                            saveNgTrial(*lp.objective,false);
                        std::vector<StageRoute> keep;
                        for(const auto& col:rmp.columns()) {remaining();if(ngRouteAllowed(col.route,*next,result.context))keep.push_back(col.route);else ++result.ngFilteredColumns;}
                        ngProgress.previousBound=bound.lowerBound;
                        if(mandatory)++result.ngMandatoryAugmentations;else ++result.ngAugmentations;
                        result.ng=next;ro.ng=next;
                        workReason=mandatory?RootPricingWork::NgMandatory:RootPricingWork::NgStrengthen;
                        log.action=mandatory?"mandatory ng refinement":"selective ng augmentation";log.elapsedSeconds=elapsed();
                        rebuild(&keep,log);continue;
                    }
                    if(result.rootNgPreprocessStarted && !ngProgress.saved) {
                        if(!ngProgress.ordinaryStopped && !log.ngDecision.empty()) {
                            // An accepted pass had no successor. Leave the
                            // completed pass's outcome available in ngDecision.
                            log.ngNoSuccessor=true;
                        }
                        // Root preprocessing is over before cutting starts. Later
                        // cut closures/children may still request mandatory ng.
                        ngProgress.ordinaryStopped=true;
                        shared->finishRootNg(true);
                    }
                }
                const bool separationAllowed=o.cuts.mode!=CutMode::Off &&
                    (o.cuts.scope==CutScope::EveryNode || (node?node->depth==0:result.context.decisions.empty()));
                if(result.status==RootCgStatus::LpConverged && separationAllowed) {
                    if(o.cuts.routeoptSchedule) {
                        if(!o.routeoptSchedule && !result.cutLoop.initialized)shared->observeRouteLength(rmp.columns());
                        if(!branchGainRecorded && node && node->depth>0 && node->parentLpObjective) {
                            result.cutLoop.branchImprovement=shared->recordBranchImprovement(node->depth,node->branchSide,
                                *lp.objective-*node->parentLpObjective);
                            branchGainRecorded=true;
                        }
                        NodeCgDetail::finishCutBatch(result,lp,shared->upperBound());
                        cutRepricing=false;
                    }
                    const auto maxSeconds=std::chrono::duration<double>(Clock::time_point::max()-Clock::now()).count()/2;
                    const auto deadline=Clock::now()+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(std::min(remaining(),maxSeconds)));
                    // Explicit manual cuts are a diagnostic contract, not managed cuts.
                    auto retired=o.manualRccSets.empty() && !inspectedClosedRows
                        ?manageCuts(*shared,lp,rmp.columns(),o.cuts,deadline,result):nullptr;
                    if(retired) {
                        std::size_t retiredRcc=0,retiredLm=0;
                        std::vector<Cuts::CutId> retiredIds;
                        for(const auto& cut:result.cuts->definitions)
                            if(std::none_of(retired->definitions.begin(),retired->definitions.end(),[&](const auto& c){return c.id==cut.id;}))
                                {retiredIds.push_back(cut.id);(cut.family==Cuts::CutFamily::Rcc?retiredRcc:retiredLm)++;}
                        workReason=RootPricingWork::Retirement;
                        log.action="retire inactive cuts and rebuild Phase-I";log.elapsedSeconds=elapsed();
                        remaining();
                        // No allocating operations between invalidating evidence and publication.
                        if(o.routeoptSchedule && o.cuts.routeoptSchedule && mode==DVRP_NodeSolver::Mode::Full &&
                           !result.cutLoop.stopped && !o.cuts.lm.shrinkMemory && o.inPlaceDomainUpdates)
                            retirement=NodeCgDetail::RetirementReference{bound.lowerBound,lp.cuts->revision,retired};
                        result.snapshot.reset();result.status=RootCgStatus::Error;
                        result.cuts=retired;ro.cuts=retired;
                        log.retiredCutIds.swap(retiredIds);
                        ++result.cutStatistics.retirementPasses;
                        result.cutStatistics.retiredRcc+=retiredRcc;result.cutStatistics.retiredLm+=retiredLm;
                        rebuild(nullptr,log);
                        if(o.cuts.routeoptSchedule) {
                            inspectedClosedRows=true;
                            // The old CG proof remains a valid scalar bound but
                            // cannot certify the reduced row set for enumeration.
                            box.initialized=true;level=PricingLevel::Exact;
                            costMethod=RmpLpMethod::Dual;
                            log.action=retirement?"retire near-zero dual rows; reoptimize for next cut round":
                                "retire near-zero dual rows; certify reduced RMP";
                        }
                        continue;
                    }
                    auto reduced=o.manualRccSets.empty()?NodeCgDetail::shrinkCutMemory(*shared,lp,rmp.columns(),o.cuts,deadline,result):nullptr;
                    if(reduced) {
                        std::size_t removed=0;
                        for(std::size_t i=0;i<result.cuts->definitions.size();++i) {
                            const auto& a=result.cuts->definitions[i];const auto& b=reduced->definitions.at(i);
                            removed+=a.memory.size()-b.memory.size()+a.arcMemory.size()-b.arcMemory.size();
                            for(const auto& [key,prior]:a.byStart) {
                                const auto& after=b.byStart.at(key);
                                removed+=prior.memory.size()-after.memory.size()+prior.arcMemory.size()-after.arcMemory.size();
                            }
                        }
                        workReason=RootPricingWork::CutShrink;
                        log.action="shrink cut memory and rebuild Phase-I";log.elapsedSeconds=elapsed();remaining();
                        result.snapshot.reset();result.status=RootCgStatus::Error;
                        result.cuts=reduced;ro.cuts=reduced;++result.cutStatistics.memoryReductions;
                        result.cutStatistics.memoryEntriesRemoved+=removed;
                        rebuild(nullptr,log);continue;
                    }
                    if(submitBatch(lp,log,deadline))continue;
                }
                if(result.status==RootCgStatus::LpConverged && !o.routeoptSchedule)
                    shared->observeRouteLength(rmp.columns());
                log.action=result.message; log.elapsedSeconds=elapsed(); remaining();
                if(o.routeoptColumnLifecycle && result.status==RootCgStatus::LpConverged)
                    remember(log,true); // Export only the surviving closed-node pool, not every CG batch.
                if(o.lpReuse.enabled && mode==DVRP_NodeSolver::Mode::Full && result.status==RootCgStatus::LpConverged &&
                   lp.phase==RmpPhase::Cost && o.lpReuse.maxCachedColumns>0 && model->columns().size()<=o.lpReuse.maxCachedColumns) {
                    if(o.lpReuse.inheritBasis){Meter meter{result.lpReuse.basisSeconds};result.basis=model->captureBasis();}
                    if(o.lpReuse.cloneParentModel){Meter meter{result.lpReuse.modelSeconds};
                        result.modelToken=shared->cacheModel(std::move(model),o.lpReuse.maxCachedColumns);
                        if(result.modelToken)++result.lpReuse.modelsCached;}
                    remaining();
                }
                break;
            }
        } catch (const Stop& e) { result.status=e.status; result.message=e.message; }
        catch (const RouteCatalogLimit& e) { result.status=RootCgStatus::ResourceLimit; result.message=e.what(); }
        catch (const NumericalFailure& e) { result.status=RootCgStatus::NumericalUnresolved; result.message=e.what(); }
        catch (const std::bad_alloc&) { result.status=RootCgStatus::ResourceLimit; result.message="root CG allocation failed"; }
        catch (const std::exception& e) { result.status=RootCgStatus::Error; result.message=e.what(); }
        // Includes destruction of the local pricing/RMP. Cooperative budget, not hard real-time.
        result.seconds=elapsed();
        if(result.cuts){result.cutStatistics.active=std::max(result.cutStatistics.active,result.cuts->definitions.size());
            for(const auto& c:result.cuts->definitions){
                result.cutStatistics.maxMemory=std::max(result.cutStatistics.maxMemory,c.memory.size());
                result.cutStatistics.maxArcMemory=std::max(result.cutStatistics.maxArcMemory,c.arcMemory.size());
                for(const auto& [key,m]:c.byStart) {
                    result.cutStatistics.maxMemory=std::max(result.cutStatistics.maxMemory,m.memory.size());
                    result.cutStatistics.maxArcMemory=std::max(result.cutStatistics.maxArcMemory,m.arcMemory.size());
                }
            }
        }
        if (std::isfinite(o.timeLimitSeconds) && o.timeLimitSeconds>=0 && result.seconds>=o.timeLimitSeconds
            && (result.status==RootCgStatus::LpConverged || result.status==RootCgStatus::LpInfeasible)) {
            result.status=RootCgStatus::TimeLimit; result.message="root time budget exhausted during result finalization";
        }
        if (!result.iterations.empty()) {
            auto& last=result.iterations.back(); last.elapsedSeconds=result.seconds;
            if (result.status!=RootCgStatus::LpConverged && result.status!=RootCgStatus::LpInfeasible) last.action=result.message;
        }
        if(result.status!=RootCgStatus::LpConverged){result.basis.reset();result.modelToken.reset();}
        return result;
    }
    RootCgResult DVRP_RootCgController::solve(const StageProblem& s,const RootCgOptions& o) const {
        return solve(s,BranchContext{},o);
    }
    RootCgResult DVRP_RootCgController::solve(const StageProblem& s,const BranchContext& c,const RootCgOptions& o) const {
        return solveNode(s,c,o,nullptr,nullptr);
    }
    RootCgResult DVRP_NodeSolver::solve(StageSolveSession& session,const NodeState& node,const RootCgOptions& o,Mode mode) const {
        return solveNode(session.data()->stage,node.context,o,&session,&node,mode);
    }

}
