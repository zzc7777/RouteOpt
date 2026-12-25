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
#include <iostream>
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
        struct RouteVerificationFailure : std::runtime_error {
            using std::runtime_error::runtime_error;
        };
        void finite(double x, const char* field) { input(std::isfinite(x), std::string(field)+" must be finite"); }
        void location(Location p) { finite(p.x,"x"); finite(p.y,"y"); }
        int count(std::size_t size) {
            input(size <= static_cast<std::size_t>(std::numeric_limits<int>::max()),"solver index capacity exceeded");
            return static_cast<int>(size);
        }
        OptimizationStamp freshStamp(const RmpOptions& options) {
            static std::atomic_size_t generations{0};
            return {++generations,options.ng?options.ng->revision:0,options.cuts?options.cuts->revision:0};
        }
        bool extends(const BranchContext& child,const BranchContext& parent) {
            if(child.strategy!=parent.strategy)return false;
            for(const auto& d:parent.decisions)
                if(std::find(child.decisions.begin(),child.decisions.end(),d)==child.decisions.end())return false;
            return true;
        }
        bool sameRows(const std::vector<RmpRow>& a,const std::vector<RmpRow>& b) {
            if(a.size()!=b.size())return false;
            for(std::size_t i=0;i<a.size();++i) {
                const auto& x=a[i];const auto& y=b[i];
                if(x.kind!=y.kind || x.key!=y.key || x.lpRow!=y.lpRow || x.branch!=y.branch ||
                    x.cutId!=y.cutId || x.rhs!=y.rhs || x.sense!=y.sense)return false;
            }
            return true;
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
            checked(owner.solver.loadEnv(nullptr),"load solver environment/license");
            ++owner.statistics->environmentsCreated;
        }
    };
    RmpEnvironment::RmpEnvironment():impl_(std::make_unique<Impl>()){}
    RmpEnvironment::~RmpEnvironment()=default;
    std::shared_ptr<const SolverResourceStatistics> RmpEnvironment::statistics() const {return impl_->owner.statistics;}

    // Backend-neutral status arrays; stage identities remain local and are not serialized.
    class RmpBasisSnapshot {
    public:
        std::shared_ptr<const StageData> data;
        std::shared_ptr<const NgState> ng;
        std::shared_ptr<const CutState> cuts;
        BranchContext context;
        std::vector<RmpRow> rows;
        std::vector<int> artificialRows, columnStatus, rowStatus;
        std::vector<std::pair<int,std::vector<int>>> routes;
    };

    namespace RmpDetail {
        // Kept separately testable: raw solver RC belongs to RAW duals, not to
        // sign-projected inequality duals. Projection still has its OWN strict
        // feasibility and complementarity checks; no tolerance is enlarged.
        double verifiedRouteReducedCost(double solverRc,double rawExpected,double projectedExpected,double value) {
            const char* reason = !near(solverRc,rawExpected) ? "identity" :
                (!std::isfinite(projectedExpected) || projectedExpected < -TOLERANCE) ? "dual_feasibility" :
                !near(value*projectedExpected,0) ? "complementarity" : nullptr;
            if(reason) {
                std::ostringstream message;message<<std::setprecision(17)
                    <<"DVRP RMP verification: route dual/reduced cost reason="<<reason
                    <<" solver_rc="<<solverRc<<" raw_expected_rc="<<rawExpected
                    <<" projected_expected_rc="<<projectedExpected<<" lambda="<<value
                    <<" identity_error="<<solverRc-rawExpected<<" tolerance="<<TOLERANCE;
                throw RouteVerificationFailure(message.str());
            }
            return projectedExpected;
        }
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
        std::map<int,int> customerRows, externalRows, capacityRows;
        std::map<DirectedArc,int> branchRows;
        // BbNode::obtainBrcMap: the private trial matrix is constant across
        // candidate pairs. Occurrence counts and LP indices are model-local.
        std::map<DirectedArc,std::vector<std::pair<int,int>>> trialArcColumns;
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
        bool recentOptimal{}; // Only the most recent successful solve may export a start.
        bool trialRestored{}; // Trial row removed; coefficients only, never a basis or LP receipt.
        bool domainMayNeedPhaseI{};
        // Only a validated CURRENT Phase-I result authorizes the phase transition.
        // No LP vectors/duals are retained as an internal duplicate of the public result.
        struct FeasibilityReceipt { std::size_t revision; double artificialMass; };
        std::optional<FeasibilityReceipt> feasibility;
        std::vector<double> primalBuffer, dualBuffer, rawDualBuffer, reducedCostBuffer, rawReducedCostBuffer, activityBuffer;
        struct SoftColumn {int lp,row;double sign,objective,upper;};
        std::vector<SoftColumn> softColumns;
        bool softBoxActive{};
        int totalColumns() const {return count(artificialRows.size()+columns.size()+softColumns.size());}
        double routeLoad(const StageRoute& r) const {
            double load=0;for(int id:r.customerSequence)load+=stage.customers.at(customerRows.at(id)).demand;
            return load;
        }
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
            stamp=freshStamp(options);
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
        struct CloneTag {};
        Impl(const Impl& source,BranchContext branches,RmpOptions opts,CloneTag)
            :data(source.data),stage(data->stage),environment(source.environment),context(std::move(branches)),
             options(std::move(opts)),rows(source.rows),customerRows(source.customerRows),externalRows(source.externalRows),capacityRows(source.capacityRows),
             branchRows(source.branchRows),cutRows(source.cutRows),artificialRows(source.artificialRows),
             stamp(freshStamp(options)),columns(source.columns),columnRows(source.columnRows),columnCuts(source.columnCuts),
             columnIds(source.columnIds),phase(source.phase) {
            input(source.revision<std::numeric_limits<std::size_t>::max(),"model revision exhausted");
            revision=source.revision+1;
            owner.ownsEnvironment=false;owner.statistics=environment->impl_->owner.statistics;
            owner.solver.env=source.owner.solver.env;
            // A matrix clone is not a validated LP solution/basis receipt.
            owner.solver.model=source.owner.solver.copyModel();
            ++owner.statistics->modelsCreated;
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
            if(options.relaxCapacity)for(const auto& start:stage.externalStarts) {
                const int row=count(rows.size());capacityRows.emplace(start.startKey,row);
                RmpRow entry;entry.kind=RmpRowKind::ExternalCapacity;entry.key=start.startKey;
                entry.lpRow=row;entry.rhs=start.remainingCapacity;entry.sense='L';rows.push_back(entry);
            }
            if(options.cuts)for(const auto& c:options.cuts->definitions) {
                const int row=count(rows.size());cutRows.emplace(c.id,row);
                RmpRow entry;entry.kind=RmpRowKind::Cut;entry.lpRow=row;
                entry.cutId=c.id;entry.rhs=c.rhs;entry.sense='L';rows.push_back(entry);
            }
        }
        void requireUsable() const {
            if (!usable) throw std::logic_error("DVRP RMP invalidated by solver/numerical failure; rebuild the model");
        }
        void invalidateResult(bool trialRowOnly=false) {
            input(revision<std::numeric_limits<std::size_t>::max(),"model revision exhausted");
            ++revision; feasibility.reset();recentOptimal=false;trialRestored=false;
            if(!trialRowOnly)trialArcColumns.clear();
        }
        void removeColumns(const std::vector<std::size_t>& deleted) {
            if(deleted.empty())return;
            input(std::is_sorted(deleted.begin(),deleted.end()) &&
                std::adjacent_find(deleted.begin(),deleted.end())==deleted.end() && deleted.back()<columns.size(),
                "invalid real column deletion set");
            // Allocate/copy every sidecar BEFORE changing the solver. The final
            // swap is nonthrowing; failures after solver mutation poison this RMP.
            std::vector<RmpColumn> kept;kept.reserve(columns.size()-deleted.size());
            std::vector<std::vector<int>> keptRows;keptRows.reserve(kept.capacity());
            std::vector<std::vector<std::pair<int,int>>> keptCuts;keptCuts.reserve(kept.capacity());
            std::map<RouteKey,std::size_t> keptIds;
            std::vector<int> solverIndices;solverIndices.reserve(deleted.size());
            std::size_t d=0;
            for(std::size_t i=0;i<columns.size();++i) {
                if(d<deleted.size() && deleted[d]==i){solverIndices.push_back(columns[i].lpColumn);++d;continue;}
                auto column=columns[i];column.id=kept.size();
                column.lpColumn-=count(solverIndices.size());
                keptIds.emplace(RouteKey{column.route.startKey,column.route.customerSequence},column.id);
                kept.push_back(std::move(column));keptRows.push_back(columnRows[i]);keptCuts.push_back(columnCuts[i]);
            }
            for(auto& soft:softColumns)
                soft.lp-=count(std::lower_bound(solverIndices.begin(),solverIndices.end(),soft.lp)-solverIndices.begin());
            invalidateResult();
            try {
                checked(owner.solver.delVars(count(solverIndices.size()),solverIndices.data()),"delete real columns");
                checked(owner.solver.updateModel(),"update after column deletion");
                columns.swap(kept);columnRows.swap(keptRows);columnCuts.swap(keptCuts);columnIds.swap(keptIds);
            } catch(...) {usable=false;throw;}
        }
        void restartFeasibility() {
            const int na=count(artificialRows.size()),total=count(artificialRows.size()+columns.size());
            std::vector<double> objective(total,0);std::fill_n(objective.begin(),na,1.);
            invalidateResult();
            try {
                for(int a=0;a<na;++a)checked(owner.solver.setColUpper(a,SOLVER_INFINITY),"release cloned artificial");
                if(total)checked(owner.solver.changeObj(0,total,objective.data()),"reset cloned Phase-I objective");
                checked(owner.solver.updateModel(),"update cloned Phase-I");phase=RmpPhase::Feasibility;
            } catch(...) {usable=false;throw;}
        }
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
                if ((!options.relaxCapacity && load > start.remainingCapacity+TOLERANCE) || begin > c.dueDate+TOLERANCE) feasible = false;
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
            r.relaxCapacity=options.relaxCapacity;r.softBoxActive=softBoxActive;
            return r;
        }
        void readOptimal(RmpLpResult& r) {
            const auto began=std::chrono::steady_clock::now();
            auto& solver = owner.solver;
            const int nr = count(rows.size()), na=count(artificialRows.size()), nc = count(columns.size()), total = totalColumns();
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
            r.dataStatistics.readSeconds+=std::chrono::duration<double>(readEnd-began).count();
            auto& activity=activityBuffer; activity.assign(nr,0);
            double actualObjective = 0, actualCost = 0, artificialMass = 0;
            for (double value : x) verify(std::isfinite(value) && value >= -TOLERANCE,"invalid primal variable");
            for (double value : dual) verify(std::isfinite(value),"nonfinite dual");
            rawDualBuffer=dual;
            rawReducedCostBuffer=rc;
            for(const auto& [id,h]:cutRows) {
                const double raw=dual[h];dual[h]=RmpDetail::feasibleCutDual(raw);
                if(raw>0) {++r.dataStatistics.projectedCutDuals;r.dataStatistics.largestProjectedCutDual=std::max(r.dataStatistics.largestProjectedCutDual,raw);}
            }
            for(const auto& [key,h]:capacityRows) {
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
                double rawExpectedRc = objectiveCoefficient;
                for (int h : columnRows.at(col.id)) {
                    activity[h] += value; expectedRc -= dual[h];rawExpectedRc -= rawDualBuffer[h];
                }
                for (auto [h,a] : columnCuts.at(col.id)) {
                    activity[h] += value*a; expectedRc -= dual[h]*a;rawExpectedRc -= rawDualBuffer[h]*a;
                }
                if(col.route.startKey && options.relaxCapacity) {
                    const auto h=capacityRows.at(col.route.startKey);const double load=routeLoad(col.route);
                    activity[h]+=value*load;expectedRc-=dual[h]*load;
                    rawExpectedRc-=rawDualBuffer[h]*load;
                }
                try {
                    rc[col.lpColumn]=RmpDetail::verifiedRouteReducedCost(rc[col.lpColumn],rawExpectedRc,expectedRc,value);
                } catch(const RouteVerificationFailure& failure) {
                    std::ostringstream detail;detail<<failure.what()<<std::setprecision(17)
                        <<" stage="<<stage.stageId<<" revision="<<revision<<" phase="<<static_cast<int>(phase)
                        <<" rmp_column_id="<<col.id<<" lp_column="<<col.lpColumn<<" start="<<col.route.startKey
                        <<" projected_duals="<<r.dataStatistics.projectedCutDuals<<" customers=[";
                    for(int id:col.route.customerSequence)detail<<id<<',';
                    detail<<']';
                    // A real matrix/index mismatch must NOT be treated as a
                    // numerical retry. Inspect the ACTUAL failed solver column.
                    std::map<int,double> coefficients;
                    for(int h:columnRows.at(col.id))++coefficients[h];
                    for(auto [h,a]:columnCuts.at(col.id))coefficients[h]+=a;
                    if(col.route.startKey && options.relaxCapacity)
                        coefficients[capacityRows.at(col.route.startKey)]+=routeLoad(col.route);
                    double actualObjectiveCoefficient{};
                    checked(solver.getObj(col.lpColumn,1,&actualObjectiveCoefficient),"diagnose column objective");
                    bool mismatch=actualObjectiveCoefficient!=objectiveCoefficient;
                    detail<<" model_objective="<<actualObjectiveCoefficient<<" cached_objective="<<objectiveCoefficient;
                    double modelRc=actualObjectiveCoefficient;
                    for(int h=0;h<nr;++h) {
                        double actual{};checked(solver.getCoeff(h,col.lpColumn,actual),"diagnose column coefficient");
                        modelRc-=rawDualBuffer[h]*actual;
                        const double cached=coefficients.contains(h)?coefficients.at(h):0;
                        if(actual!=cached) {mismatch=true;detail<<" row_mismatch="<<h<<':'<<actual<<'/'<<cached;}
                    }
                    detail<<" model_expected_rc="<<modelRc<<" matrix_matches="<<std::boolalpha<<!mismatch;
                    r.dataStatistics.verificationSeconds+=std::chrono::duration<double>(
                        std::chrono::steady_clock::now()-readEnd).count();
                    if(mismatch)throw std::runtime_error(detail.str());
                    throw RouteVerificationFailure(detail.str());
                }
                actualCost += value*col.cost; actualObjective += value*objectiveCoefficient;
            }
            double dualObjective=0;
            for(const auto& soft:softColumns) {
                const double value=x[soft.lp],expected=soft.objective-soft.sign*dual[soft.row];
                verify(value<=soft.upper+TOLERANCE,"softbox upper bound");
                verify(near(expected,rc[soft.lp]),"softbox reduced cost");
                verify(near(value*std::max(expected,0.),0) && near((soft.upper-value)*std::min(expected,0.),0),"softbox complementarity");
                activity[soft.row]+=soft.sign*value;actualObjective+=soft.objective*value;
                dualObjective+=soft.upper*std::min(expected,0.);r.softBoxMass+=std::max(0.,value);
                r.maxSoftBoxValue=std::max(r.maxSoftBoxValue,value);
            }
            for(const auto& row:rows) {
                const int h=row.lpRow;dualObjective+=row.rhs*dual[h];
                if(row.sense=='L') {
                    verify(activity[h]<=row.rhs+TOLERANCE,"cut inequality residual");
                    verify(dual[h]<=0,"positive <= cut dual");
                    verify(near((row.rhs-activity[h])*dual[h],0),"cut slack complementarity");
                } else verify(std::abs(activity[h]-row.rhs)<=TOLERANCE,"coverage/start equality residual");
            }
            verify(near(objective,actualObjective),"primal objective mismatch");
            verify(near(objective,dualObjective),"primal/dual objective gap");
            RmpDuals d{stage.stageId,revision,phase,{},{}};
            d.context = context;d.stamp=stamp;d.ng=options.ng;d.cuts=options.cuts;
            d.relaxCapacity=options.relaxCapacity;
            for(const auto& [key,h]:capacityRows)d.capacityDuals.emplace(key,dual[h]);
            for(const auto& [id,h]:cutRows)d.cutDuals.emplace(id,dual[h]);
            for(const auto& [a,h]:branchRows)d.branches.emplace(a,dual[h]);
            for (const auto& [id,h] : customerRows) d.customers.emplace(id,dual[h]);
            for (const auto& [key,h] : externalRows) d.externalStarts.emplace(key,dual[h]);
            for(const auto& col:columns){r.lambda.push_back(x[col.lpColumn]);r.reducedCosts.push_back(rc[col.lpColumn]);}
            r.duals = std::move(d);
            r.objective = objective; r.artificialSum = artificialMass;
            if (phase == RmpPhase::Cost) {
                verify(std::isfinite(actualCost+stage.fixedCostAfterTau),"reported cost overflow");
                r.routeCost = actualCost; r.totalPlannedCost = actualCost+stage.fixedCostAfterTau;
            }
            r.dataStatistics.verificationSeconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-readEnd).count();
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
    DVRP_RmpController::DVRP_RmpController(std::unique_ptr<Impl> impl):impl_(std::move(impl)){}
    DVRP_RmpController::~DVRP_RmpController() = default;

    const std::vector<RmpColumn>& DVRP_RmpController::columns() const { impl_->requireUsable(); return impl_->columns; }
    std::size_t DVRP_RmpController::lpColumnCount() const {impl_->requireUsable();return static_cast<std::size_t>(impl_->totalColumns());}
    std::size_t DVRP_RmpController::routeOptColumnCount() const {
        impl_->requireUsable();
        return 1+impl_->columns.size()+impl_->softColumns.size();
    }
    bool DVRP_RmpController::belongsTo(const StageData* data,const RmpEnvironment* environment) const noexcept {
        return impl_->data.get()==data && impl_->environment.get()==environment;
    }

    std::shared_ptr<const RmpBasisSnapshot> DVRP_RmpController::captureBasis() const {
        const auto& p=*impl_;p.requireUsable();
        if(!p.recentOptimal || p.rows.empty() || !p.softColumns.empty())return {};
        auto out=std::make_shared<RmpBasisSnapshot>();
        out->columnStatus.resize(p.artificialRows.size()+p.columns.size());out->rowStatus.resize(p.rows.size());
        const auto& solver=p.owner.solver;
        bool available=false;
        checked(solver.getBasis(out->columnStatus.data(),out->rowStatus.data(),&available),"capture complete LP basis");
        if(!available)return {};
        out->data=p.data;out->ng=p.options.ng;out->cuts=p.options.cuts;out->context=p.context;
        out->rows=p.rows;out->artificialRows=p.artificialRows;out->routes.reserve(p.columns.size());
        for(const auto& c:p.columns)out->routes.emplace_back(c.route.startKey,c.route.customerSequence);
        return out;
    }

    bool DVRP_RmpController::restoreBasis(const RmpBasisSnapshot& source) {
        auto& p=*impl_;p.requireUsable();
        if(!p.softColumns.empty() || source.data!=p.data || source.ng!=p.options.ng || source.cuts!=p.options.cuts ||
            !extends(p.context,source.context) || !sameRows(p.rows,source.rows) ||
            p.artificialRows!=source.artificialRows || source.rowStatus.size()!=p.rows.size() ||
            source.columnStatus.size()!=source.artificialRows.size()+source.routes.size())return false;
        const auto na=p.artificialRows.size();
        std::vector<int> statuses(na+p.columns.size(),SolverAtLower);
        for(std::size_t a=0;a<na;++a) {
            const int status=source.columnStatus[a];
            if(status!=SolverBasic && status!=SolverAtLower && status!=SolverAtUpper)return false;
            // The Cost artificial may have been nonbasic at its fixed upper bound.
            // In Phase-I that upper bound is infinity, so keep the same zero at LB.
            statuses[a]=p.phase==RmpPhase::Feasibility && status==SolverAtUpper?SolverAtLower:status;
        }
        for(std::size_t i=0;i<source.routes.size();++i) {
            const int status=source.columnStatus[na+i];
            if(status!=SolverBasic && status!=SolverAtLower)return false; // Real bounds are [0,+infinity).
            const auto found=p.columnIds.find(source.routes[i]);
            if(found==p.columnIds.end()) {if(status==SolverBasic)return false;continue;}
            statuses[na+found->second]=status;
        }
        p.invalidateResult();
        try {
            // Whole basis operation; the adapter translates backend encodings.
            checked(p.owner.solver.setBasis(statuses.data(),source.rowStatus.data()),
                "restore complete LP basis");
        } catch(...) {p.usable=false;throw;} // Failed basis writes have no rollback guarantee.
        return true;
    }

    std::unique_ptr<DVRP_RmpController> DVRP_RmpController::cloneFor(const BranchContext& context,RmpOptions options,
                                                                  bool* basisRestored,bool useBasis,
                                                                  const std::vector<std::size_t>* seeds) const {
        if(basisRestored)*basisRestored=false;
        const auto& p=*impl_;p.requireUsable();
        finite(options.timeLimitSeconds,"timeLimitSeconds");input(options.timeLimitSeconds>=0,"negative LP time limit");
        const auto child=normalizeBranches(p.stage,context);
        // testNgArcPair has restored the original matrix, not an LP solution.
        // A complete parent basis still requires a verified optimal LP.
        const bool trialTemplate=seeds && !useBasis && p.trialRestored;
        if((!p.recentOptimal && !trialTemplate) || !p.softColumns.empty() || options.relaxCapacity!=p.options.relaxCapacity ||
            p.phase!=RmpPhase::Cost || options.ng!=p.options.ng || options.cuts!=p.options.cuts ||
            !extends(child,p.context))return {};
        // In ng, a new 1-side adds an equality AND its artificial column. That is
        // not a same-layout clone and deliberately follows the normal cold path.
        if(p.options.ng && ngBranchRows(child)!=ngBranchRows(p.context))return {};
        // Apply the branch once to the screened, ordered parent export.
        std::vector<std::size_t> deleted;
        std::size_t next=0;
        for(const auto& col:p.columns) {
            if(seeds && (next==seeds->size() || col.id!=(*seeds)[next])) {
                deleted.push_back(col.id);continue;
            }
            ++next;
            const bool allowed=options.ng?ngRouteAllowed(col.route,*options.ng,child):routeAllowed(col.route,child);
            if(!allowed)deleted.push_back(col.id);
        }
        if(seeds && next!=seeds->size())return {};
        const auto basis=useBasis?captureBasis():nullptr;
        auto copy=std::make_unique<Impl>(p,child,std::move(options),Impl::CloneTag{});
        copy->removeColumns(deleted);copy->restartFeasibility();
        auto result=std::unique_ptr<DVRP_RmpController>(new DVRP_RmpController(std::move(copy)));
        const bool restored=basis && result->restoreBasis(*basis);
        if(basisRestored)*basisRestored=restored;
        return result;
    }

    std::unique_ptr<DVRP_RmpController> DVRP_RmpController::checkpoint() const {
        const auto& p=*impl_;p.requireUsable();
        input(p.phase==RmpPhase::Cost && p.recentOptimal && p.softColumns.empty(),
            "cut checkpoint requires an unperturbed Cost optimum");
        return std::unique_ptr<DVRP_RmpController>(new DVRP_RmpController(
            std::make_unique<Impl>(p,p.context,p.options,Impl::CloneTag{})));
    }

    std::size_t DVRP_RmpController::updateDomain(std::shared_ptr<const NgState> ng,std::shared_ptr<const CutState> cuts,bool rowsOnly) {
        auto& p=*impl_;p.requireUsable();
        if(ng)validateNgState(*ng,*p.data);
        if(cuts)validateCutState(*cuts,*p.data);
        input(!cuts || p.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
        input(bool(ng)==bool(p.options.ng),"ng enable/disable changes the equality layout; cold-build required");
        input(!rowsOnly || ng==p.options.ng,"cut-only update cannot change the ng domain");
        if(ng==p.options.ng && cuts==p.options.cuts)return 0;
        if(cuts && p.options.cuts)for(const auto& c:cuts->definitions)
            for(const auto& old:p.options.cuts->definitions)if(c.id==old.id)
                input(c.family==old.family && c.customers==old.customers && c.rhs==old.rhs &&
                    c.numerator==old.numerator && c.denominator==old.denominator && c.multipliers==old.multipliers &&
                    c.vehicleWeights==old.vehicleWeights,
                    "CutId cannot change its base inequality");
        std::vector<std::size_t> deleted;
        // Changing a coefficient or adding/removing a cut row cannot change
        // route admissibility. Branch history is fixed for this RMP.
        if(ng!=p.options.ng)
            for(const auto& c:p.columns)if(!(ng?ngRouteAllowed(c.route,*ng,p.context):routeAllowed(c.route,p.context)))deleted.push_back(c.id);
        // Clear row-owned perturbations BEFORE rows move. Real columns and the
        // solver basis are retained; this is not a new model or a new LP proof.
        clearSoftBox();
        p.removeColumns(deleted);
        if(cuts==p.options.cuts) {
            auto options=p.options;options.ng=std::move(ng);
            const auto stamp=freshStamp(options);p.invalidateResult();
            p.options=std::move(options);p.stamp=stamp;p.domainMayNeedPhaseI=p.phase==RmpPhase::Cost;
            return deleted.size();
        }
        std::map<Cuts::CutId,const Cuts::CutDefinition*> definitions;
        if(cuts)for(const auto& c:cuts->definitions)definitions.emplace(c.id,&c);
        CutState changed;changed.data=p.data;changed.revision=cuts?cuts->revision:1;
        std::set<Cuts::CutId> changedIds;
        if(cuts)for(const auto& c:cuts->definitions) {
            const Cuts::CutDefinition* old=nullptr;
            if(p.options.cuts)for(const auto& v:p.options.cuts->definitions)if(v.id==c.id){old=&v;break;}
            if(!old || old->family!=c.family || old->customers!=c.customers || old->multipliers!=c.multipliers ||
                old->vehicleWeights!=c.vehicleWeights ||
                old->numerator!=c.numerator || old->denominator!=c.denominator || old->memoryMode!=c.memoryMode ||
                old->memory!=c.memory || old->arcMemory!=c.arcMemory || old->byStart!=c.byStart) {
                changed.definitions.push_back(c);changedIds.insert(c.id);
            }
        }
        std::vector<RmpRow> rows;std::map<Cuts::CutId,int> cutRows;
        std::vector<int> removedRows;
        for(auto row:p.rows) {
            if(row.kind==RmpRowKind::Cut && !definitions.contains(*row.cutId)) {removedRows.push_back(row.lpRow);continue;}
            row.lpRow=count(rows.size());
            if(row.kind==RmpRowKind::Cut) {
                input(row.rhs==definitions.at(*row.cutId)->rhs,"existing cut RHS changed");
                cutRows.emplace(*row.cutId,row.lpRow);
            }
            rows.push_back(std::move(row));
        }
        const auto retained=rows.size();
        if(cuts)for(const auto& c:cuts->definitions)if(!cutRows.contains(c.id)) {
            RmpRow row;row.kind=RmpRowKind::Cut;row.cutId=c.id;row.lpRow=count(rows.size());row.rhs=c.rhs;row.sense='L';
            cutRows.emplace(c.id,row.lpRow);rows.push_back(row);
        }
        std::vector<std::vector<std::pair<int,int>>> coefficients;coefficients.reserve(p.columns.size());
        std::map<std::pair<int,int>,double> changes;
        for(const auto& c:p.columns) {
            std::vector<std::pair<int,int>> entries;
            for(auto [oldRow,value]:p.columnCuts.at(c.id)) {
                const auto id=*p.rows.at(oldRow).cutId;
                if(cutRows.contains(id)) {
                    if(changedIds.contains(id))changes[{cutRows.at(id),c.lpColumn}]=0;
                    else entries.emplace_back(cutRows.at(id),value);
                }
            }
            if(!changed.definitions.empty())for(auto [id,value]:evaluateCuts(changed,c.route)) {
                const int row=cutRows.at(id);entries.emplace_back(row,value);changes[{row,c.lpColumn}]=value;
            }
            coefficients.push_back(std::move(entries));
        }
        std::vector<int> cr,cc;std::vector<double> cv;
        cr.reserve(changes.size());cc.reserve(changes.size());cv.reserve(changes.size());
        for(auto [index,value]:changes){cr.push_back(index.first);cc.push_back(index.second);cv.push_back(value);}
        std::vector<int> begins(rows.size()-retained,0);std::vector<char> senses;std::vector<double> rhs;
        for(std::size_t i=retained;i<rows.size();++i){senses.push_back(rows[i].sense);rhs.push_back(rows[i].rhs);}
        auto options=p.options;options.ng=std::move(ng);options.cuts=std::move(cuts);
        const auto stamp=freshStamp(options);
        p.invalidateResult();
        try {
            if(!removedRows.empty())checked(p.owner.solver.delConstraints(count(removedRows.size()),removedRows.data()),"delete retired cut rows");
            checked(p.owner.solver.updateModel(),"apply cut row deletions");
            if(!begins.empty())checked(p.owner.solver.addConstraints(count(begins.size()),0,begins.data(),nullptr,nullptr,
                senses.data(),rhs.data(),nullptr),"add cut rows in place");
            checked(p.owner.solver.updateModel(),"update cut row layout");
            if(!cv.empty())checked(p.owner.solver.XchangeCoeffs(cv.size(),cr.data(),cc.data(),cv.data()),"update cut coefficients in place");
            checked(p.owner.solver.updateModel(),"commit domain update");
            p.rows.swap(rows);p.cutRows.swap(cutRows);p.columnCuts.swap(coefficients);p.options=std::move(options);p.stamp=stamp;
            p.domainMayNeedPhaseI=p.phase==RmpPhase::Cost;
        } catch(...) {p.usable=false;throw;}
        return deleted.size();
    }

    std::size_t DVRP_RmpController::cleanColumns(const RmpLpResult& lp,double minReducedCost,std::size_t maxRemove) {
        auto& p=*impl_;p.requireUsable();
        finite(minReducedCost,"cleanup minimum reduced cost");input(minReducedCost>=0,"negative cleanup reduced cost");
        input(p.recentOptimal && p.phase==RmpPhase::Cost && lp.status==RmpLpStatus::OptimalRmp && lp.phase==p.phase &&
            lp.stageId==p.stage.stageId && lp.context==p.context && lp.stamp==p.stamp && lp.modelRevision==p.revision &&
            lp.ng==p.options.ng && lp.cuts==p.options.cuts && lp.lambda.size()==p.columns.size() &&
            lp.reducedCosts.size()==p.columns.size() && lp.objective && std::isfinite(*lp.objective) &&
            lp.artificialSum && std::isfinite(*lp.artificialSum) && *lp.artificialSum>=0 && *lp.artificialSum<=TOLERANCE,
            "cleanup requires this model's current zero-artificial Cost optimum");
        if(!maxRemove || p.columns.empty())return 0;
        const auto basis=captureBasis();if(!basis)return 0;
        const int na=count(p.artificialRows.size()),nc=count(p.columns.size());
        std::vector<double> x(nc),rc(nc);
        double objective=0;
        checked(p.owner.solver.getX(na,nc,x.data()),"read current cleanup primal");
        checked(p.owner.solver.getRC(na,nc,rc.data()),"read current cleanup reduced costs");
        checked(p.owner.solver.getObjVal(&objective),"read current cleanup objective");
        input(near(objective,*lp.objective),"cleanup snapshot objective changed");
        std::vector<std::size_t> deleted;deleted.reserve(std::min(maxRemove,p.columns.size()));
        for(std::size_t i=0;i<p.columns.size();++i) {
            // Same revision can have another degenerate optimum after solveLp;
            // never use caller-owned lambda/RC without checking actual solver data.
            input(std::isfinite(x[i]) && x[i]==lp.lambda[i] && near(rc[i],lp.reducedCosts[i]),
                "cleanup snapshot does not match current solver values");
            if(deleted.size()<maxRemove && x[i]==0. && basis->columnStatus[na+i]==SolverAtLower && rc[i]>minReducedCost)
                deleted.push_back(i);
        }
        p.removeColumns(deleted);return deleted.size();
    }

    std::size_t DVRP_RmpController::cleanColumnsRouteOpt(const RmpLpResult& lp,double keepFraction) {
        auto& p=*impl_;p.requireUsable();
        input(std::isfinite(keepFraction)&&keepFraction>=0&&keepFraction<1,"invalid column keep fraction");
        input(p.recentOptimal && p.phase==RmpPhase::Cost && lp.status==RmpLpStatus::OptimalRmp && lp.phase==p.phase &&
            lp.stageId==p.stage.stageId && lp.context==p.context && lp.stamp==p.stamp && lp.modelRevision==p.revision &&
            lp.ng==p.options.ng && lp.cuts==p.options.cuts && lp.relaxCapacity==p.options.relaxCapacity &&
            lp.softBoxActive==p.softBoxActive && lp.lambda.size()==p.columns.size() && lp.reducedCosts.size()==p.columns.size() &&
            lp.artificialSum && *lp.artificialSum<=TOLERANCE,"RouteOpt cleanup requires this model's current Cost optimum");
        if(p.columns.empty())return 0;
        // rm_cols.cpp computes the quantile on all but the leading auxiliary
        // column. Here the entire Phase-I block plays that role. Perturbations
        // participate in the statistic, but only a real route may be removed.
        std::vector<double> raw(p.totalColumns()),ordered;
        ordered.reserve(p.columns.size()+p.softColumns.size());
        checked(p.owner.solver.getRC(0,count(raw.size()),raw.data()),"read RouteOpt cleanup rc");
        for(const auto& col:p.columns) {
            const double rc=raw.at(col.lpColumn);
            input(std::isfinite(rc) && near(rc,p.rawReducedCostBuffer.at(col.lpColumn))
                && near(lp.reducedCosts.at(col.id),p.reducedCostBuffer.at(col.lpColumn)),"stale cleanup reduced costs");
            ordered.push_back(rc);
        }
        for(const auto& perturbation:p.softColumns) {
            const double value=raw.at(perturbation.lp);
            input(std::isfinite(value),"nonfinite perturbation reduced cost");
            ordered.push_back(value);
        }
        const auto at=std::min(ordered.size()-1,static_cast<std::size_t>(ordered.size()*keepFraction));
        std::nth_element(ordered.begin(),ordered.begin()+at,ordered.end());
        const double threshold=std::max(ordered[at],TOLERANCE);
        std::vector<std::size_t> deleted;
        for(const auto& col:p.columns)if(raw[col.lpColumn]>threshold)deleted.push_back(col.id);
        p.removeColumns(deleted);return deleted.size();
    }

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
                const int lp = count(p.artificialRows.size()+p.softColumns.size()+id);
                pending.push_back({id,route,*cost,lp}); pendingIds.emplace(std::move(key),id); ids.push_back(id);
            }
        }
        if (pending.empty()) return ids;
        count(p.artificialRows.size()+p.softColumns.size()+p.columns.size()+pending.size());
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
            if(p.options.relaxCapacity && col.route.startKey)
                coefficients[p.capacityRows.at(col.route.startKey)]+=p.routeLoad(col.route);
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

    std::vector<std::size_t> DVRP_RmpController::addInitialRoutes(bool missingOnly) {
        auto& p = *impl_; p.requireUsable();
        std::vector<StageRoute> routes;
        auto tryRoute = [&](StageRoute route) {
            if(missingOnly && p.columnIds.contains(Impl::RouteKey{route.startKey,route.customerSequence}))return;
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

    RmpLpResult DVRP_RmpController::solveLp(double timeLimitSeconds, RmpLpMethod method) {
        if (!std::isfinite(timeLimitSeconds) || timeLimitSeconds < 0)
            throw std::invalid_argument("LP time limit must be finite and nonnegative");
        auto& p = *impl_;
        const auto begin = std::chrono::steady_clock::now();
        auto result = p.resultHeader(); p.feasibility.reset();p.recentOptimal=false;p.trialRestored=false;
        try {
            p.requireUsable();
            checked(p.owner.solver.setEnvTimeLimit(timeLimitSeconds),"LP time limit");
            // Every solve resets the serial stage environment. A Phase-I retry
            // must not inherit a cost LP's barrier or reoptimization method.
            int algorithm=p.options.dualSimplex?SOLVER_DUAL_SIMPLEX:SOLVER_AUTOMATIC;
            if(p.phase==RmpPhase::Cost) {
                switch(method) {
                    case RmpLpMethod::Barrier: algorithm=SOLVER_BARRIER;break;
                    case RmpLpMethod::Primal: algorithm=SOLVER_PRIMAL_SIMPLEX;break;
                    case RmpLpMethod::Dual: algorithm=SOLVER_DUAL_SIMPLEX;break;
                    case RmpLpMethod::Configured: break;
                }
            }
            checked(p.owner.solver.setEnvMethod(algorithm),"LP method");
            if (p.rows.empty()) {
                result.status = RmpLpStatus::OptimalRmp;
                result.message = "Empty RMP: analytic optimum (no solver status)";
            } else {
                const auto optimizeBegin=std::chrono::steady_clock::now();
                const int optimizeCode=p.owner.solver.optimize();
                double iterations{};
                checked(p.owner.solver.getIterationCount(&iterations),"simplex iteration count");
                verify(std::isfinite(iterations) && iterations>=0 && iterations<static_cast<double>(std::numeric_limits<std::size_t>::max()),"invalid simplex iteration count");
                result.dataStatistics.simplexIterations=static_cast<std::size_t>(iterations);
                result.dataStatistics.optimizeSeconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-optimizeBegin).count();
                checked(optimizeCode,"LP optimize");
                int raw = 0; checked(p.owner.solver.getStatus(&raw),"LP status");
                if(p.domainMayNeedPhaseI && p.phase==RmpPhase::Cost &&
                    Solver::classifyStatus(raw,false).termination==SolverTermination::Infeasible) {
                    // Infeasibility of the CURRENT POOL is not a node proof.
                    if(p.softBoxActive)clearSoftBox(); // Phase-I only contains real columns and artificials.
                    // Reopen artificials on the same model, retaining its rows.
                    p.restartFeasibility();p.domainMayNeedPhaseI=false;
                    const auto left=std::max(0.,timeLimitSeconds-std::chrono::duration<double>(
                        std::chrono::steady_clock::now()-begin).count());
                    auto retry=solveLp(left);
                    retry.dataStatistics.optimizeSeconds+=result.dataStatistics.optimizeSeconds;
                    retry.dataStatistics.simplexIterations+=result.dataStatistics.simplexIterations;
                    retry.solveSeconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
                    return retry;
                }
                result.rawStatus = raw; result.status = RmpDetail::classifyLpStatus(raw);
                if(result.status==RmpLpStatus::OptimalRmp)p.domainMayNeedPhaseI=false;
                result.message = std::string(Solver::backendName())+" LP status="+std::to_string(raw);
            }
            if (result.status == RmpLpStatus::OptimalRmp) {
                try {p.readOptimal(result);}
                catch(const RouteVerificationFailure& first) {
#if SOLVER_TYPE == 1
                    const std::string original=first.what();
                    const double remaining=std::max(0.,timeLimitSeconds-
                        std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count());
                    std::cerr<<"RMP_VERIFY_RETRY "<<original<<" remaining_seconds="<<remaining<<'\n';
                    auto statistics=result.dataStatistics;
                    result=p.resultHeader();result.dataStatistics=statistics;
                    if(remaining<=0) {
                        result.status=RmpLpStatus::TimeLimit;
                        result.message="RMP verification retry has no remaining LP budget; "+original;
                    } else {
                        const auto retryBegin=std::chrono::steady_clock::now();
                        checked(p.owner.solver.refineLpForVerification(remaining),"strict LP verification retry");
                        double iterations{};checked(p.owner.solver.getIterationCount(&iterations),"retry simplex iteration count");
                        verify(std::isfinite(iterations) && iterations>=0 && iterations<static_cast<double>(
                            std::numeric_limits<std::size_t>::max()-result.dataStatistics.simplexIterations),"invalid retry iteration count");
                        result.dataStatistics.simplexIterations+=static_cast<std::size_t>(iterations);
                        result.dataStatistics.optimizeSeconds+=std::chrono::duration<double>(
                            std::chrono::steady_clock::now()-retryBegin).count();
                        int raw{};checked(p.owner.solver.getStatus(&raw),"LP verification retry status");
                        result.rawStatus=raw;result.status=RmpDetail::classifyLpStatus(raw);
                        result.message="CPLEX strict LP verification retry status="+std::to_string(raw);
                        if(result.status==RmpLpStatus::OptimalRmp) {
                            try {p.readOptimal(result);}
                            catch(const std::exception& second) {
                                throw std::runtime_error(std::string(second.what())+"; first_attempt={"+original+"}");
                            }
                        }
                        std::cerr<<"RMP_VERIFY_RETRY_RESULT stage="<<p.stage.stageId<<" raw_status="<<raw
                            <<" verified="<<(result.status==RmpLpStatus::OptimalRmp?"true":"false")<<'\n';
                    }
#else
                    throw; // This task adds no unverified backend recovery policy.
#endif
                }
                if(result.status==RmpLpStatus::OptimalRmp) {
                    p.recentOptimal=true;
                    if(p.phase==RmpPhase::Feasibility)
                        p.feasibility=Impl::FeasibilityReceipt{p.revision,*result.artificialSum};
                } else if(result.status==RmpLpStatus::Error)p.usable=false;
            }
            else if (result.status == RmpLpStatus::Error) {
                p.usable = false;
                result.message += "; unexpected auxiliary LP failure, NOT proof of stage infeasibility";
            }
        } catch (const std::bad_alloc&) {
            p.usable = false; p.feasibility.reset();p.recentOptimal=false; throw; // Let the root caller classify resource exhaustion.
        } catch (const std::exception& e) {
            const auto raw = result.rawStatus;
            result = p.resultHeader(); result.rawStatus = raw; result.message = e.what();
            p.usable = false; p.feasibility.reset();p.recentOptimal=false;
        }
        result.dataStatistics.preparedColumns=p.preparedColumns;
        result.dataStatistics.preparedRowEntries=p.preparedRowEntries;
        result.solveSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
        return result;
    }

    // Private testing RMP only. Like call_branching.hpp::processLPTesting,
    // add one row, test zero, flip to one, and remove the row before reuse.
    std::array<RmpArcTrial,2> DVRP_RmpController::testNgArcPair(
        const DirectedArc& arc,double seconds,double perSideSeconds) {
        auto& p=*impl_;p.requireUsable();
        input(p.options.ng && p.phase==RmpPhase::Cost && p.softColumns.empty() &&
              isArcStrategy(p.context.strategy),"arc testing needs the unperturbed ng Cost pool");
        input(std::isfinite(seconds)&&seconds>=0&&std::isfinite(perSideSeconds)&&perSideSeconds>=0,
              "invalid branch LP allowance");
        std::array<RmpArcTrial,2> tests{};
        if(!seconds||!perSideSeconds)return tests;
        const auto began=std::chrono::steady_clock::now();
        auto elapsed=[&]{return std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();};
        if(p.trialArcColumns.empty()) {
            // Never publish a partial map on timeout. Project with the DVRP
            // strategy so source keys and the distinct return endpoint survive.
            decltype(p.trialArcColumns) index;
            for(const auto& c:p.columns) {
                if(elapsed()>=seconds)return tests;
                for(const auto& edge:routeBranchArcs(c.route,p.context.strategy)) {
                    auto& entries=index[edge];
                    if(!entries.empty() && entries.back().first==c.lpColumn)++entries.back().second;
                    else entries.emplace_back(c.lpColumn,1);
                }
            }
            p.trialArcColumns.swap(index);
        }
        const auto found=p.trialArcColumns.find(arc);
        if(found==p.trialArcColumns.end() || elapsed()>=seconds)return tests;
        std::vector<int> cols;std::vector<double> values;
        cols.reserve(found->second.size());values.reserve(found->second.size());
        for(auto [column,multiplicity]:found->second) {
            cols.push_back(column);values.push_back(double(multiplicity));
        }
        int row=count(p.rows.size());
        auto& solver=p.owner.solver;
        p.invalidateResult(/*trialRowOnly=*/true);
        try {
            // processLPTesting does not need a basis for these two scores.
            // The trial session owns its environment; restore crossover for
            // subsequent heuristic probes, including on a failed LP.
            checked(solver.setEnvCrossOver(SOLVER_CROSSOVER_DOWN),"disable trial LP crossover");
            checked(solver.addConstraint(count(cols.size()),cols.data(),values.data(),SOLVER_EQUAL,0.,nullptr),
                    "add trial arc row");
            for(std::size_t side=0;side<2;++side) {
                const double start=side?elapsed():0.;
                const double deadline=std::min(seconds,start+perSideSeconds);
                if(elapsed()>=seconds)break;
                auto& trial=tests[side];trial.attempted=true;
                if(side) {
                    double rhs=1.;
                    checked(solver.setRhs(row,1,&rhs),"flip trial arc row");
                }
                checked(solver.updateModel(),"update trial arc row");
                checked(solver.setEnvMethod(SOLVER_BARRIER),"trial LP method");
                auto left=deadline-elapsed();
                if(left>0) {
                    checked(solver.setEnvTimeLimit(left),"trial LP time limit");
                    checked(solver.optimize(),"trial LP optimize");
                    int raw{};checked(solver.getStatus(&raw),"trial LP status");
                    if(RmpDetail::classifyLpStatus(raw)==RmpLpStatus::OptimalRmp) {
                        double obj{};checked(solver.getObjVal(&obj),"trial objective");
                        verify(std::isfinite(obj),"non-finite trial objective");
                        std::vector<double> x(p.totalColumns());
                        checked(solver.getX(0,p.totalColumns(),x.data()),"trial primal");
                        bool integral=true;
                        for(const auto& c:p.columns) {
                            const auto value=x[c.lpColumn];
                            verify(std::isfinite(value),"non-finite trial route value");
                            if(std::abs(value)<=TOLERANCE)continue;
                            if(std::abs(value-1.)>TOLERANCE) {integral=false;break;}
                            trial.integralProposal.push_back(c.route);
                        }
                        if(!integral)trial.integralProposal.clear();
                        if(elapsed()<deadline)trial.objective=obj;
                    }
                }
                trial.seconds=elapsed()-start;
            }
            checked(solver.delConstraints(1,&row),"delete trial arc row");
            checked(solver.updateModel(),"restore trial matrix");
            checked(solver.setEnvCrossOver(SOLVER_CROSSOVER_DEFAULT),"restore trial LP crossover");
            p.trialRestored=true;
        } catch(...) {
            p.usable=false;
            solver.setEnvCrossOver(SOLVER_CROSSOVER_DEFAULT);
            throw;
        }
        return tests;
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
            verify(nr == count(p.rows.size()) && nc == p.totalColumns(),"model dimensions");
            // Public model contracts do not expose native solver types.
            checked(solver.isContinuousLp(&s.continuousLp),"inspect continuous LP type");
            verify(s.continuousLp,"expected continuous LP");
            s.rhs.resize(nr); s.senses.resize(nr);
            if (nr) { checked(solver.getRhs(0,nr,s.rhs.data()),"inspect RHS"); checked(solver.getSense(0,nr,s.senses.data()),"inspect sense"); }
            for (int col = 0; col < nc; ++col) {
                RmpSnapshotColumn c; c.lpColumn = col;
                for(const auto& route:p.columns)if(route.lpColumn==col){c.routeId=route.id;break;}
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

    void DVRP_RmpController::shrinkSoftBox() {
        auto& p=*impl_;p.requireUsable();
        input(p.phase==RmpPhase::Cost && p.softBoxActive,"softbox not active");
        p.invalidateResult();
        try {
            for(auto& col:p.softColumns) {
                col.upper/=10.;
                checked(p.owner.solver.setColUpper(col.lp,col.upper),"shrink softbox radius");
            }
            checked(p.owner.solver.updateModel(),"shrink softbox");
            p.domainMayNeedPhaseI=true; // Cleanup may have removed routes needed with tighter bounds.
        } catch(...) {p.usable=false;throw;}
    }
    void DVRP_RmpController::setSoftBox(const RmpDuals& center,double delta,double gamma) {
        auto& p=*impl_;p.requireUsable();
        input(p.phase==RmpPhase::Cost && center.stageId==p.stage.stageId && center.stamp==p.stamp,"softbox context");
        input(std::isfinite(delta)&&delta>=0&&std::isfinite(gamma)&&gamma>=0&&gamma<1,"softbox parameters");
        auto price=[&](const RmpRow& row) {
            switch(row.kind) {
                case RmpRowKind::Customer:return center.customers.at(row.key);
                case RmpRowKind::ExternalStart:return center.externalStarts.at(row.key);
                case RmpRowKind::ExternalCapacity:return center.capacityDuals.at(row.key);
                case RmpRowKind::Branch:return center.branches.at(*row.branch);
                default:return center.cutDuals.at(*row.cutId);
            }
        };
        p.invalidateResult();
        try {
            const bool create=p.softColumns.empty();
            if(create) {
                int first=p.totalColumns();
                std::vector<int> begins,indices;std::vector<double> values,obj,lb,ub;
                for(const auto& row:p.rows)for(double sign:{1.,-1.}) {
                    const double cost=sign*price(row)+delta,upper=std::max(1.,std::abs(row.rhs))*gamma;
                    begins.push_back(count(indices.size()));indices.push_back(row.lpRow);values.push_back(sign);
                    obj.push_back(cost);lb.push_back(0);ub.push_back(upper);
                    p.softColumns.push_back({first++,row.lpRow,sign,cost,upper});
                }
                if(!obj.empty())checked(p.owner.solver.addVars(count(obj.size()),count(values.size()),begins.data(),indices.data(),values.data(),obj.data(),lb.data(),ub.data(),nullptr,nullptr),"add softbox columns");
            } else for(auto& col:p.softColumns) {
                col.objective=col.sign*price(p.rows[col.row])+delta;
                col.upper=std::max(1.,std::abs(p.rows[col.row].rhs))*gamma;
                checked(p.owner.solver.changeObj(col.lp,1,&col.objective),"update softbox price");
                checked(p.owner.solver.setColUpper(col.lp,col.upper),"update softbox radius");
            }
            checked(p.owner.solver.updateModel(),"update softbox");p.softBoxActive=gamma>0&&!p.softColumns.empty();
        } catch(...) {p.usable=false;throw;}
    }
    void DVRP_RmpController::clearSoftBox() {
        auto& p=*impl_;p.requireUsable();if(p.softColumns.empty())return;
        std::vector<int> indices;for(const auto& col:p.softColumns)indices.push_back(col.lp);
        p.invalidateResult();
        try {
            if(!indices.empty())checked(p.owner.solver.delVars(count(indices.size()),indices.data()),"remove softbox columns");
            checked(p.owner.solver.updateModel(),"remove softbox perturbations");
            for(auto& route:p.columns)route.lpColumn-=count(std::lower_bound(indices.begin(),indices.end(),route.lpColumn)-indices.begin());
            p.softColumns.clear();p.softBoxActive=false;
            p.domainMayNeedPhaseI=true;
        } catch(...) {p.usable=false;throw;}
    }
}
