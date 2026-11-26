/*
 * Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation: sparse row/column construction follows
 * packages/application/cvrp/src/node/src/node.cpp and
 * packages/application/cvrp/src/add_column/src/add_column.cpp.
 * Unlike the original single Big-M column, each equality has a Phase-I variable.
 */
#include "rmp_controller.hpp"
#include "cut_controller.hpp"
#include "solver.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>
#include <sstream>
#include <iomanip>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
    namespace {
        void checked(int code, const char* operation) {
            if (code) throw std::runtime_error(std::string(operation) + ": solver API code=" + std::to_string(code));
        }
        void input(bool ok, const std::string& why) {
            if (!ok) throw std::invalid_argument("DVRP RMP: " + why);
        }
        void verify(bool ok, const char* why) {
            if (!ok) throw std::runtime_error(std::string("DVRP RMP verification: ") + why);
        }
        bool near(double a, double b) {
            return std::isfinite(a) && std::isfinite(b)
                && std::abs(a-b) <= TOLERANCE * std::max({1.0,std::abs(a),std::abs(b)});
        }
        void finite(double x, const char* field) { input(std::isfinite(x), std::string(field)+" must be finite"); }
        void location(Location p) { finite(p.x,"x"); finite(p.y,"y"); }
        int count(std::size_t size) {
            input(size <= static_cast<std::size_t>(std::numeric_limits<int>::max()),"solver index capacity exceeded");
            return static_cast<int>(size);
        }
        // Solver itself owns raw handles and is copyable; keep ownership here instead.
        struct ModelOwner {
            Solver solver{};
            bool ownsEnvironment{true};
            std::shared_ptr<SolverResourceStatistics> statistics;
            ModelOwner() { solver.env = nullptr; solver.model = nullptr; }
            ModelOwner(const ModelOwner&) = delete;
            ModelOwner& operator=(const ModelOwner&) = delete;
            ~ModelOwner() {
                if (solver.model) { solver.freeModel(); if(statistics)++statistics->modelsDestroyed; }
                if (solver.env && ownsEnvironment) { solver.freeEnv(); if(statistics)++statistics->environmentsDestroyed; }
            }
        };
    }

    struct RmpEnvironment::Impl {
        ModelOwner owner;
        Impl() {
            owner.statistics=std::make_shared<SolverResourceStatistics>();
            checked(owner.solver.loadEnv(nullptr),"load CPLEX environment/license");
            ++owner.statistics->environmentsCreated;
        }
    };
    RmpEnvironment::RmpEnvironment():impl_(std::make_unique<Impl>()){}
    RmpEnvironment::~RmpEnvironment()=default;
    std::shared_ptr<const SolverResourceStatistics> RmpEnvironment::statistics() const {return impl_->owner.statistics;}

    namespace RmpDetail {
        double feasibleCutDual(double raw) {
            verify(std::isfinite(raw) && raw<=TOLERANCE,"nonfinite/materially positive <= cut dual");
            // With nonnegative RCC coefficients/RHS, reducing sigma to zero increases all
            // real reduced costs and decreases the dual objective. Recheck BOTH below.
            // Negative values, even tiny ones, are never dropped.
            return std::min(0.0,raw);
        }
        // Internal policy, shared by solveLp and deterministic status tests.
        RmpLpStatus classifyLpStatus(int rawStatus) {
            switch (Solver::classifyStatus(rawStatus,false).termination) {
                case SolverTermination::Optimal: return RmpLpStatus::OptimalRmp;
                case SolverTermination::TimeLimit: return RmpLpStatus::TimeLimit;
                default: return RmpLpStatus::Error; // Auxiliary LP infeasibility is NOT a stage proof.
            }
        }
    }

    struct DVRP_RmpController::Impl {
        std::shared_ptr<const StageData> data;
        const StageProblem& stage;
        std::shared_ptr<RmpEnvironment> environment;
        BranchContext context;
        RmpOptions options;
        ModelOwner owner;
        std::vector<RmpRow> rows;
        std::map<int,int> customerRows, externalRows;
        std::map<DirectedArc,int> branchRows;
        std::map<Cuts::CutId,int> cutRows;
        std::vector<int> artificialRows; // Artificial column index -> equality row (not total row count).
        OptimizationStamp stamp;
        std::vector<RmpColumn> columns;
        // Model-local immutable structure, preserving repetitions AND accumulation order.
        std::vector<std::vector<int>> columnRows;
        std::vector<std::vector<std::pair<int,int>>> columnCuts; // Model/cut-version-local sparse coefficients.
        using RouteKey = std::pair<int,std::vector<int>>;
        std::map<RouteKey,std::size_t> columnIds;
        RmpPhase phase{RmpPhase::Feasibility};
        std::size_t revision{};
        bool usable{true};
        // Only a validated CURRENT Phase-I result authorizes the phase transition.
        // No LP vectors/duals are retained as an internal duplicate of the public result.
        struct FeasibilityReceipt { std::size_t revision; double artificialMass; };
        std::optional<FeasibilityReceipt> feasibility;
        std::vector<double> primalBuffer, dualBuffer, reducedCostBuffer, activityBuffer;
        mutable std::size_t preparedColumns{}, preparedRowEntries{};

        Impl(std::shared_ptr<const StageData> source, const BranchContext& branches, RmpOptions opts,
             std::shared_ptr<RmpEnvironment> env)
            : data(std::move(source)), stage(data ? data->stage : throw std::invalid_argument("null stage data")), environment(std::move(env)),
              context(normalizeBranches(stage,branches)), options(opts) {
            if(options.ng)validateNgState(*options.ng,*data);
            if(options.cuts) {
                validateCutState(*options.cuts,*data);
                input(context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
            }
            if(options.ng || options.cuts) {
                static std::atomic_size_t generations{0};
                stamp={++generations,options.ng?options.ng->revision:0,options.cuts?options.cuts->revision:0};
            }
            validateStage();
            auto& solver = owner.solver;
            if(!environment)environment=std::make_shared<RmpEnvironment>();
            owner.ownsEnvironment=false;
            owner.statistics=environment->impl_->owner.statistics;
            solver.env=environment->impl_->owner.solver.env;
            checked(solver.setEnvOutputFlag(0,true),"set output flag");
            checked(solver.setEnvThreads(1,true),"set threads");
            checked(solver.setEnvFeasibilityTol(TOLERANCE,true),"set feasibility tolerance");
            checked(solver.setEnvTimeLimit(options.timeLimitSeconds),"set LP time limit");
            checked(solver.newModel("dvrp_rmp",0,nullptr,nullptr,nullptr,nullptr,nullptr),"new model");
            ++owner.statistics->modelsCreated;
            checked(solver.setModelSense(SOLVER_MIN_SENSE),"minimize");
            const int nr = count(rows.size());
            if (nr) {
                const int na=count(artificialRows.size());
                std::vector<int> emptyBeg(nr,0), indices(na);
                std::iota(indices.begin(),indices.end(),0);
                std::vector<char> senses;std::vector<double> rhs;
                for(const auto& row:rows){senses.push_back(row.sense);rhs.push_back(row.rhs);}
                std::vector<double> ones(na,1), lower(na,0), upper(na,SOLVER_INFINITY);
                checked(solver.addConstraints(nr,0,emptyBeg.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr),"add mixed rows");
                // Cuts have solver inequality slack, NOT an artificial variable.
                if(na)checked(solver.addVars(na,na,indices.data(),artificialRows.data(),ones.data(),ones.data(),
                                       lower.data(),upper.data(),nullptr,nullptr),"add artificial columns");
            }
            checked(solver.updateModel(),"update model");
        }
        void validateStage() {
            finite(options.timeLimitSeconds,"timeLimitSeconds");
            input(options.timeLimitSeconds >= 0,"timeLimitSeconds must be nonnegative");
            count(stage.customers.size()+stage.externalStarts.size());
            for(const auto& c:stage.customers) {
                const int row=count(rows.size());customerRows.emplace(c.id,row);
                rows.push_back({RmpRowKind::Customer,c.id,row});
            }
            for(const auto& k:stage.externalStarts) {
                const int row=count(rows.size());externalRows.emplace(k.startKey,row);
                rows.push_back({RmpRowKind::ExternalStart,k.startKey,row});
            }
            if(options.ng)for(const auto& a:ngBranchRows(context)) {
                const int row=count(rows.size());branchRows.emplace(a,row);
                rows.push_back({RmpRowKind::Branch,row,row,a});
            }
            for(const auto& row:rows)artificialRows.push_back(row.lpRow);
            if(options.cuts)for(const auto& c:options.cuts->definitions) {
                const int row=count(rows.size());cutRows.emplace(c.id,row);
                RmpRow entry;entry.kind=RmpRowKind::Cut;entry.lpRow=row;
                entry.cutId=c.id;entry.rhs=c.rhs;entry.sense='L';rows.push_back(entry);
            }
        }
        void requireUsable() const {
            if (!usable) throw std::logic_error("DVRP RMP invalidated by solver/numerical failure; rebuild the model");
        }
        void invalidateResult() { ++revision; feasibility.reset(); }
        const StartSpec& startFor(int key) const {
            if (key == 0) return stage.originStart;
            const auto found = externalRows.find(key);
            input(found != externalRows.end(),"unknown startKey="+std::to_string(key));
            return stage.externalStarts[found->second-stage.customers.size()];
        }
        std::vector<int> rowIndices(const StageRoute& route) const {
            std::vector<int> result;
            for (int id : route.customerSequence) result.push_back(customerRows.at(id));
            if (route.startKey) result.push_back(externalRows.at(route.startKey));
            if(!branchRows.empty())for(const auto& a:routeBranchArcs(route,context.strategy))
                if(auto it=branchRows.find(a);it!=branchRows.end())result.push_back(it->second);
            ++preparedColumns; preparedRowEntries += result.size();
            return result;
        }
        std::vector<std::pair<int,int>> cutCoefficients(const StageRoute& route) const {
            std::vector<std::pair<int,int>> result;
            if(options.cuts)for(auto [id,value]:evaluateCuts(*options.cuts,route))result.emplace_back(cutRows.at(id),value);
            return result;
        }
        // Independent of test/stage_reference: never trust a caller-supplied route cost.
        std::optional<double> evaluate(const StageRoute& route) const {
            const auto& start = startFor(route.startKey);
            input(start.kind == StartKind::External || !route.customerSequence.empty(),"origin route must visit a customer");
            std::set<int> visited;
            double load = 0, time = start.startTime, cost = 0;
            Location position = start.location;
            int previousIndex=0;
            auto arc=[&](int to,Location destination) {
                if(!data->resourcesPrepared)return routeOptDistance(position,destination);
                return previousIndex==0 ? data->sourceDistances.at(start.startKey).at(to)
                                        : data->distances.at(previousIndex).at(to);
            };
            bool feasible = true;
            for (int id : route.customerSequence) {
                const auto it = customerRows.find(id);
                input(it != customerRows.end(),"unknown customer ID="+std::to_string(id));
                input(options.ng || visited.insert(id).second,"repeated customer ID="+std::to_string(id));
                const auto& c = stage.customers[it->second];
                const int local=it->second+1;
                const double length = arc(local,c.location);
                load += c.demand; cost += length;
                const double begin = std::max(time+length,c.readyTime);
                time = begin+c.serviceTime;
                finite(load,"route load"); finite(cost,"route cost"); finite(time,"service completion");
                if (load > start.remainingCapacity+TOLERANCE || begin > c.dueDate+TOLERANCE) feasible = false;
                position = c.location;
                previousIndex=local;
            }
            const double length = arc(data->n()+1,stage.returnDepot.location);
            cost += length; time += length;
            finite(cost,"route cost"); finite(time,"return arrival");
            if (time > stage.returnDepot.deadline+TOLERANCE) feasible = false;
            return feasible ? std::optional<double>(cost) : std::nullopt;
        }
        RmpLpResult resultHeader() const {
            RmpLpResult r;
            r.stageId = stage.stageId; r.modelRevision = revision; r.phase = phase;
            r.context = context;r.stamp=stamp;r.ng=options.ng;r.cuts=options.cuts;
            return r;
        }
        void readOptimal(RmpLpResult& r) {
            const auto began=std::chrono::steady_clock::now();
            auto& solver = owner.solver;
            const int nr = count(rows.size()), na=count(artificialRows.size()), nc = count(columns.size()), total = na+nc;
            auto& x=primalBuffer; auto& dual=dualBuffer; auto& rc=reducedCostBuffer;
            x.assign(total,0); dual.assign(nr,0); rc.assign(total,0);
            double objective = 0;
            if (total) {
                checked(solver.getX(0,total,x.data()),"read primal");
                checked(solver.getRC(0,total,rc.data()),"read reduced costs");
                checked(solver.getObjVal(&objective),"read objective");
            }
            if (nr) checked(solver.getDual(0,nr,dual.data()),"read dual");
            const auto readEnd=std::chrono::steady_clock::now();
            r.dataStatistics.readSeconds=std::chrono::duration<double>(readEnd-began).count();
            auto& activity=activityBuffer; activity.assign(nr,0);
            double actualObjective = 0, actualCost = 0, artificialMass = 0;
            for (double value : x) verify(std::isfinite(value) && value >= -TOLERANCE && value <= 1+TOLERANCE,"invalid primal variable");
            for (double value : dual) verify(std::isfinite(value),"nonfinite dual");
            for(const auto& [id,h]:cutRows) {
                const double raw=dual[h];dual[h]=RmpDetail::feasibleCutDual(raw);
                if(raw>0) {++r.dataStatistics.projectedCutDuals;r.dataStatistics.largestProjectedCutDual=std::max(r.dataStatistics.largestProjectedCutDual,raw);}
            }
            r.artificial.assign(nr,0);
            for (int a = 0; a < na; ++a) {
                const int h=artificialRows[a];
                r.artificial[h]=x[a];activity[h] = x[a]; artificialMass += std::max(0.0,x[a]);
                if (phase == RmpPhase::Feasibility) {
                    actualObjective += x[a];
                    verify(near(rc[a],1-dual[h]) && rc[a] >= -TOLERANCE,"artificial dual/reduced cost");
                    verify(near(x[a]*rc[a],0),"artificial complementarity");
                } else verify(std::abs(x[a]) <= TOLERANCE,"nonzero fixed artificial variable");
            }
            for (const auto& col : columns) {
                const double value = x[col.lpColumn];
                const double objectiveCoefficient = phase == RmpPhase::Cost ? col.cost : 0;
                double expectedRc = objectiveCoefficient;
                for (int h : columnRows.at(col.id)) { activity[h] += value; expectedRc -= dual[h]; }
                for (auto [h,a] : columnCuts.at(col.id)) { activity[h] += value*a; expectedRc -= dual[h]*a; }
                verify(near(rc[col.lpColumn],expectedRc) && expectedRc >= -TOLERANCE,"route dual/reduced cost");
                verify(near(value*expectedRc,0),"route complementarity");
                if(r.dataStatistics.projectedCutDuals)rc[col.lpColumn]=expectedRc;
                actualCost += value*col.cost; actualObjective += value*objectiveCoefficient;
            }
            double dualObjective=0;
            for(const auto& row:rows) {
                const int h=row.lpRow;dualObjective+=row.rhs*dual[h];
                if(row.kind==RmpRowKind::Cut) {
                    verify(activity[h]<=row.rhs+TOLERANCE,"cut inequality residual");
                    verify(dual[h]<=0,"positive <= cut dual");
                    verify(near((row.rhs-activity[h])*dual[h],0),"cut slack complementarity");
                } else verify(std::abs(activity[h]-row.rhs)<=TOLERANCE,"coverage/start equality residual");
            }
            verify(near(objective,actualObjective),"primal objective mismatch");
            verify(near(objective,dualObjective),"primal/dual objective gap");
            RmpDuals d{stage.stageId,revision,phase,{},{}};
            d.context = context;d.stamp=stamp;d.ng=options.ng;d.cuts=options.cuts;
            for(const auto& [id,h]:cutRows)d.cutDuals.emplace(id,dual[h]);
            for(const auto& [a,h]:branchRows)d.branches.emplace(a,dual[h]);
            for (const auto& [id,h] : customerRows) d.customers.emplace(id,dual[h]);
            for (const auto& [key,h] : externalRows) d.externalStarts.emplace(key,dual[h]);
            r.lambda.assign(x.begin()+na,x.end());
            r.reducedCosts.assign(rc.begin()+na,rc.end()); r.duals = std::move(d);
            r.objective = objective; r.artificialSum = artificialMass;
            if (phase == RmpPhase::Cost) {
                verify(std::isfinite(actualCost+stage.fixedCostAfterTau),"reported cost overflow");
                r.routeCost = actualCost; r.totalPlannedCost = actualCost+stage.fixedCostAfterTau;
            }
            r.dataStatistics.verificationSeconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-readEnd).count();
            r.dataStatistics.verifiedColumns=columns.size();
        }
    };

    DVRP_RmpController::DVRP_RmpController(const StageProblem& stage, RmpOptions options)
        : DVRP_RmpController(stage,BranchContext{},options) {}
    DVRP_RmpController::DVRP_RmpController(const StageProblem& stage, const BranchContext& context, RmpOptions options)
        : DVRP_RmpController(std::make_shared<const StageData>(stage,false),context,options,{}) {}
    DVRP_RmpController::DVRP_RmpController(std::shared_ptr<const StageData> stage,const BranchContext& context,
                                         RmpOptions options,std::shared_ptr<RmpEnvironment> env)
        : impl_(std::make_unique<Impl>(std::move(stage),context,options,std::move(env))) {}
    DVRP_RmpController::~DVRP_RmpController() = default;

    const std::vector<RmpColumn>& DVRP_RmpController::columns() const { impl_->requireUsable(); return impl_->columns; }

    std::vector<std::size_t> DVRP_RmpController::addRoutes(const std::vector<StageRoute>& routes) {
        auto& p = *impl_; p.requireUsable();
        std::vector<std::size_t> ids;
        std::vector<RmpColumn> pending;
        std::map<Impl::RouteKey,std::size_t> pendingIds;
        // Validate the WHOLE batch and allocate metadata before touching the solver.
        for (const auto& route : routes) {
            const auto cost = p.evaluate(route);
            input(cost.has_value(),"route violates capacity, time window or return deadline");
            input(p.options.ng?ngRouteAllowed(route,*p.options.ng,p.context):routeAllowed(route,p.context),"route violates node branch/ng restrictions");
            Impl::RouteKey key{route.startKey,route.customerSequence};
            if (const auto found = p.columnIds.find(key); found != p.columnIds.end()) ids.push_back(found->second);
            else if (const auto added = pendingIds.find(key); added != pendingIds.end()) ids.push_back(added->second);
            else {
                const auto id = p.columns.size()+pending.size();
                const int lp = count(p.artificialRows.size()+id);
                pending.push_back({id,route,*cost,lp}); pendingIds.emplace(std::move(key),id); ids.push_back(id);
            }
        }
        if (pending.empty()) return ids;
        count(p.artificialRows.size()+p.columns.size()+pending.size());
        std::vector<int> begins, indices;
        std::vector<std::vector<int>> pendingRows;
        std::vector<std::vector<std::pair<int,int>>> pendingCuts;
        pendingRows.reserve(pending.size());
        pendingCuts.reserve(pending.size());
        std::vector<double> values, objective, lower(pending.size(),0), upper(pending.size(),SOLVER_INFINITY);
        for (const auto& col : pending) {
            begins.push_back(count(indices.size()));
            std::map<int,double> coefficients;
            pendingRows.push_back(p.rowIndices(col.route));
            for(int row:pendingRows.back())++coefficients[row];
            pendingCuts.push_back(p.cutCoefficients(col.route));
            for(auto [row,value]:pendingCuts.back())coefficients[row]+=value;
            for(const auto& [row,value]:coefficients){indices.push_back(row);values.push_back(value);}
            objective.push_back(p.phase == RmpPhase::Cost ? col.cost : 0);
        }
        count(indices.size()); p.columns.reserve(p.columns.size()+pending.size());
        p.columnRows.reserve(p.columnRows.size()+pendingRows.size());
        p.columnCuts.reserve(p.columnCuts.size()+pendingCuts.size());
        p.invalidateResult();
        try {
            checked(p.owner.solver.addVars(count(pending.size()),count(indices.size()),begins.data(),indices.data(),
                                           values.data(),objective.data(),lower.data(),upper.data(),nullptr,nullptr),"add real columns");
            checked(p.owner.solver.updateModel(),"update after columns");
            for (auto& col : pending) p.columns.push_back(std::move(col));
            for (auto& row : pendingRows) p.columnRows.push_back(std::move(row));
            for (auto& entries : pendingCuts) p.columnCuts.push_back(std::move(entries));
            p.columnIds.merge(pendingIds);
        } catch (...) { p.usable = false; throw; }
        return ids;
    }

    std::vector<std::size_t> DVRP_RmpController::addInitialRoutes() {
        auto& p = *impl_; p.requireUsable();
        std::vector<StageRoute> routes;
        auto tryRoute = [&](StageRoute route) {
            if (p.evaluate(route) && (p.options.ng?ngRouteAllowed(route,*p.options.ng,p.context):routeAllowed(route,p.context))) routes.push_back(std::move(route));
        };
        for (const auto& start : p.stage.externalStarts) tryRoute({start.startKey,{}});
        for (const auto& c : p.stage.customers) {
            tryRoute({0,{c.id}});
            for (const auto& start : p.stage.externalStarts) tryRoute({start.startKey,{c.id}});
        }
        return addRoutes(routes);
    }

    RmpLpResult DVRP_RmpController::solveLp() {
        return solveLp(impl_->options.timeLimitSeconds);
    }

    RmpLpResult DVRP_RmpController::solveLp(double timeLimitSeconds) {
        if (!std::isfinite(timeLimitSeconds) || timeLimitSeconds < 0)
            throw std::invalid_argument("LP time limit must be finite and nonnegative");
        auto& p = *impl_;
        const auto begin = std::chrono::steady_clock::now();
        auto result = p.resultHeader(); p.feasibility.reset();
        try {
            p.requireUsable();
            checked(p.owner.solver.setEnvTimeLimit(timeLimitSeconds),"LP time limit");
            if (p.rows.empty()) {
                result.status = RmpLpStatus::OptimalRmp;
                result.message = "Empty RMP: analytic optimum (no solver status)";
            } else {
                const auto optimizeBegin=std::chrono::steady_clock::now();
                const int optimizeCode=p.owner.solver.optimize();
                result.dataStatistics.optimizeSeconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-optimizeBegin).count();
                checked(optimizeCode,"LP optimize");
                int raw = 0; checked(p.owner.solver.getStatus(&raw),"LP status");
                result.rawStatus = raw; result.status = RmpDetail::classifyLpStatus(raw);
                result.message = "CPLEX LP status="+std::to_string(raw);
            }
            if (result.status == RmpLpStatus::OptimalRmp) {
                p.readOptimal(result);
                if(p.phase==RmpPhase::Feasibility)
                    p.feasibility=Impl::FeasibilityReceipt{p.revision,*result.artificialSum};
            }
            else if (result.status == RmpLpStatus::Error) {
                p.usable = false;
                result.message += "; unexpected auxiliary LP failure, NOT proof of stage infeasibility";
            }
        } catch (const std::bad_alloc&) {
            p.usable = false; p.feasibility.reset(); throw; // Let the root caller classify resource exhaustion.
        } catch (const std::exception& e) {
            const auto raw = result.rawStatus;
            result = p.resultHeader(); result.rawStatus = raw; result.message = e.what();
            p.usable = false; p.feasibility.reset();
        }
        result.dataStatistics.preparedColumns=p.preparedColumns;
        result.dataStatistics.preparedRowEntries=p.preparedRowEntries;
        result.solveSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
        return result;
    }

    void DVRP_RmpController::enterCostPhase() {
        auto& p = *impl_; p.requireUsable();
        if (p.phase != RmpPhase::Feasibility || !p.feasibility || p.feasibility->revision!=p.revision
            || p.feasibility->artificialMass > TOLERANCE)
            throw std::logic_error("enterCostPhase requires a CURRENT optimal Phase-I result with zero artificial mass");
        const int na = count(p.artificialRows.size()), total = count(p.artificialRows.size()+p.columns.size());
        std::vector<double> objective(total,0);
        for (const auto& c : p.columns) objective[c.lpColumn] = c.cost;
        p.invalidateResult();
        try {
            for (int a = 0; a < na; ++a) checked(p.owner.solver.setColUpper(a,0),"fix artificial to zero");
            if (total) checked(p.owner.solver.changeObj(0,total,objective.data()),"restore route costs");
            checked(p.owner.solver.updateModel(),"update cost phase");
            p.phase = RmpPhase::Cost;
        } catch (...) { p.usable = false; throw; }
    }

    RmpModelSnapshot DVRP_RmpController::inspectModel() const {
        auto& p = *impl_; p.requireUsable();
        auto& solver = p.owner.solver;
        RmpModelSnapshot s;
        s.stageId = p.stage.stageId; s.modelRevision = p.revision; s.phase = p.phase; s.rows = p.rows;
        s.context = p.context;s.stamp=p.stamp;s.ng=p.options.ng;s.cuts=p.options.cuts;
        try {
            int nr = 0, nc = 0;
            checked(solver.getNumRow(&nr),"inspect rows"); checked(solver.getNumCol(&nc),"inspect columns");
            const int na=count(p.artificialRows.size());
            verify(nr == count(p.rows.size()) && nc == count(p.artificialRows.size()+p.columns.size()),"model dimensions");
            // Backend-specific inspection stays private; the public header has no CPLEX types.
            s.continuousLp = CPXgetprobtype(solver.env,solver.model) == CPXPROB_LP;
            verify(s.continuousLp,"expected continuous LP");
            s.rhs.resize(nr); s.senses.resize(nr);
            if (nr) { checked(solver.getRhs(0,nr,s.rhs.data()),"inspect RHS"); checked(solver.getSense(0,nr,s.senses.data()),"inspect sense"); }
            for (int col = 0; col < nc; ++col) {
                RmpSnapshotColumn c; c.lpColumn = col;
                if (col >= na) c.routeId = static_cast<std::size_t>(col-na);
                checked(solver.getObj(col,1,&c.objective),"inspect objective");
                checked(solver.getColLower(col,&c.lower),"inspect lower"); checked(solver.getColUpper(col,&c.upper),"inspect upper");
                for (int h = 0; h < nr; ++h) {
                    double a = 0; checked(solver.getCoeff(h,col,a),"inspect coefficient");
                    if (a != 0) c.coefficients.emplace_back(h,a);
                }
                s.columns.push_back(std::move(c));
            }
        } catch (...) { p.usable = false; p.feasibility.reset(); throw; }
        return s;
    }
}
