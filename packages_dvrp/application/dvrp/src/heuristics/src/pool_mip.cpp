/* DVRP restricted route-pool MIP heuristic. RouteOpt GPL-3.0.
 * Solver construction follows the independent test/stage_reference solver;
 * Backend status and actual solution availability are queried independently.
 * Unlike final enumeration MIP, neither pool optimality nor pool infeasibility
 * proves anything about ungenerated routes. Never mutates the node LP. */
#include "pool_mip.hpp"
#include "cut_controller.hpp"
#include "lm_src_controller.hpp"
#include "solver.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <new>
#include <set>
#include <stdexcept>
#include <utility>

namespace RouteOpt::Application::DVRP {
namespace {
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point begin) { return std::chrono::duration<double>(Clock::now()-begin).count(); }
struct TimeExpired {};
struct ResourceExceeded {};
void check(int code,const char* operation) {
    if(code)throw std::runtime_error(std::string("pool MIP ")+operation+" failed: "+std::to_string(code));
}
void require(bool condition,const char* message) {
    if(!condition)throw std::invalid_argument(std::string("pool MIP: ")+message);
}

struct MipStatus {
    PoolMipStatus status{PoolMipStatus::Error};
    bool permitsPrimal{};
};
constexpr bool permitsBestBound(SolverTermination termination,int rawStatus) {
#if SOLVER_TYPE == 0
    // SUBOPTIMAL can retain an auditable primal while failing numerical
    // optimality requirements. Do not promote its bound into the BP ledger.
    if(rawStatus==GRB_SUBOPTIMAL)return false;
#else
    (void)rawStatus;
#endif
    return termination==SolverTermination::Optimal || termination==SolverTermination::Feasible
        || termination==SolverTermination::TimeLimit || termination==SolverTermination::ResourceLimit;
}
static_assert(!permitsBestBound(SolverTermination::Error,0));
#if SOLVER_TYPE == 0
static_assert(!permitsBestBound(SolverTermination::Feasible,GRB_SUBOPTIMAL));
static_assert(permitsBestBound(SolverTermination::TimeLimit,GRB_TIME_LIMIT));
#endif
MipStatus classify(const SolverStatusInfo& status) {
    switch(status.termination) {
        case SolverTermination::Optimal:
        case SolverTermination::Feasible:return {PoolMipStatus::Feasible,status.hasPrimal};
        case SolverTermination::Infeasible:return {PoolMipStatus::PoolInfeasible,false};
        case SolverTermination::TimeLimit:return {PoolMipStatus::TimeLimit,status.hasPrimal};
        case SolverTermination::ResourceLimit:return {PoolMipStatus::ResourceLimit,status.hasPrimal};
        default:return {PoolMipStatus::Error,status.hasPrimal};
    }
}
struct ModelOwner {
    Solver solver;
    PoolMipResult& result;
    bool& cleanupFailed;
    ModelOwner(PoolMipResult& output,bool& failed):result(output),cleanupFailed(failed) {
        solver.model=nullptr;solver.env=nullptr;
    }
    ModelOwner(const ModelOwner&)=delete;
    ModelOwner& operator=(const ModelOwner&)=delete;
    ~ModelOwner() noexcept {
        if(solver.model) {
            const int code=solver.freeModel();
            if(!code)++result.modelsDestroyed;else cleanupFailed=true;
        }
        if(solver.env) {
            const int code=solver.closeEnv();
            if(!code)++result.environmentsDestroyed;else cleanupFailed=true;
        }
    }
    void create() {
        const int environmentCode=solver.loadEnv(nullptr);
        if(solver.env)++result.environmentsCreated;
        check(environmentCode,"load environment");
        check(solver.setEnvOutputFlag(0,true),"output flag");
        check(solver.setEnvThreads(1,true),"thread limit");
        check(solver.setWallClock(),"wall clock");
        check(solver.setEnvFeasibilityTol(TOLERANCE,true),"feasibility tolerance");
        check(solver.setEnvIntFeasTol(TOLERANCE,true),"integer tolerance");
        check(solver.setEnvMIPGap(0,true),"relative MIP gap");
        check(solver.setEnvMIPAbsGap(0),"absolute MIP gap");
        const int modelCode=solver.newModel("dvrp_pool_mip",0,nullptr,nullptr,nullptr,nullptr,nullptr);
        if(solver.model)++result.modelsCreated;
        check(modelCode,"create model");
        check(solver.setModelSense(SOLVER_MIN_SENSE),"objective sense");
    }
};

// RouteOpt cg.cpp::solveLPByInspection. The whole enumerated matrix is
// already available. A temporary zero upper bound denotes a dormant column;
// release every such column before MIP unless independently certified fixed.
void inspectPool(Solver& solver,const PoolInspection& request,PoolMipResult& result,
                 const std::vector<double>& costs,const std::vector<int>& begins,
                 const std::vector<int>& indices,const std::vector<double>& values,
                 const std::vector<char>& senses,const std::vector<double>& rhs,
                 std::vector<double>& upper,Clock::time_point begin,double limit) {
    constexpr std::size_t batch=50; // MaxNumRoutesInExactInspection
    const int n=static_cast<int>(costs.size());
    std::vector<double> dual(rhs.size()),rc(n);
    std::vector<std::pair<double,int>> entering;
    auto remaining=[&] {
        const double left=limit-elapsed(begin);
        if(left<=0)throw TimeExpired{};
        return left;
    };
    auto setUpper=[&](int j,double value) {
        if(upper[j]==value)return;
        check(solver.setColUpper(j,value),"inspection column bound");
        upper[j]=value;
    };
    auto releaseAll=[&] {
        for(int j=0;j<n;++j)if(!upper[j]) {remaining();setUpper(j,1.);}
    };
    const auto down=[](double x){return std::nextafter(x,-std::numeric_limits<double>::infinity());};
    for(;;) {
        check(solver.updateModel(),"update inspection LP");
        check(solver.setEnvTimeLimit(remaining()),"inspection deadline");
        const int method=result.inspectionRounds?SOLVER_PRIMAL_SIMPLEX:SOLVER_BARRIER;
        check(solver.reoptimize(method),"inspection LP");
        ++result.inspectionRounds;
        SolverStatusInfo info;
        check(solver.getStatusInfo(false,&info),"inspection LP status");
        remaining();
        if(info.termination!=SolverTermination::Optimal) {
            // A feasible LP seed is not guaranteed after representative
            // compression. Its infeasibility must never close this node.
            releaseAll();
            return;
        }
        check(solver.getDual(0,static_cast<int>(rhs.size()),dual.data()),"inspection dual");
        // A valid Lagrangian lower bound for ALL binary columns, even for
        // nonzero upper-bound duals and temporarily inactive columns.
        double bound=0.;
        for(std::size_t i=0;i<dual.size();++i) {
            if(!std::isfinite(dual[i])) {releaseAll();return;}
            if(senses[i]==SOLVER_LESS_EQUAL)dual[i]=std::min(dual[i],0.);
            if(senses[i]==SOLVER_GREATER_EQUAL)dual[i]=std::max(dual[i],0.);
            bound=down(bound+down(dual[i]*rhs[i]));
        }
        entering.clear();
        for(int j=0;j<n;++j) {
            if(j%256==0)remaining();
            const int end=j+1<n?begins[j+1]:static_cast<int>(indices.size());
            double reduced=costs[j];
            for(int k=begins[j];k<end;++k)
                reduced=down(reduced+down(-dual[indices[k]]*values[k]));
            if(!std::isfinite(reduced)) {releaseAll();return;}
            rc[j]=reduced;
            bound=down(bound+std::min(0.,reduced));
            if(!upper[j] && reduced<RC_TOLERANCE)entering.emplace_back(reduced,j);
        }
        if(entering.empty()) {
            // If x_j=1 its contribution becomes rc_j rather than min(0,rc_j).
            // Preserve ties and the stage cost summation tolerance.
            const double cutoff=request.upper+TOLERANCE*std::max(1.,request.upper);
            for(int j=0;j<n;++j) {
                if(j%256==0)remaining();
                const bool fix=std::isfinite(bound) && down(bound+std::max(0.,rc[j]))>cutoff;
                setUpper(j,fix?0.:1.);
                result.fixedColumns+=fix;
            }
            return;
        }
        if(entering.size()>batch) {
            std::nth_element(entering.begin(),entering.begin()+batch,entering.end());
            entering.resize(batch);
        }
        for(const auto& candidate:entering)setUpper(candidate.second,1.);
        result.inspectionAdded+=entering.size();
    }
}
}

void validatePoolMipOptions(const PoolMipOptions& options) {
    require(std::isfinite(options.timeLimitSeconds)&&options.timeLimitSeconds>=0,"invalid call time limit");
    require(std::isfinite(options.maxSecondsPerStage)&&options.maxSecondsPerStage>=0,"invalid stage time limit");
    require(options.minLpInterval>0&&options.minNewColumns>0,"call interval and column growth must be positive");
    require(options.maxColumns<=std::size_t(std::numeric_limits<int>::max()),"column cap exceeds solver index range");
    require(options.maxNonzeros<=std::size_t(std::numeric_limits<int>::max()),"nonzero cap exceeds solver index range");
}

PoolMipResult solvePoolMip(const StageProblem& stage,const BranchContext& context,
    std::span<const RmpColumn> columns,const PoolMipOptions& options,double timeLimitSeconds,
    const CutState* finalCuts,std::optional<PoolInspection> inspection) {
    PoolMipResult result;result.inputColumns=columns.size();
    const auto begin=Clock::now();bool cleanupFailed=false;
    try {
        validatePoolMipOptions(options);
        require(std::isfinite(timeLimitSeconds)&&timeLimitSeconds>=0,"invalid caller time limit");
        const double limit=std::min(timeLimitSeconds,options.timeLimitSeconds);
        auto remaining=[&] {return limit-elapsed(begin);};
        auto checkpoint=[&] {if(remaining()<=0)throw TimeExpired{};};
        checkpoint();
        if(columns.size()>options.maxColumns)throw ResourceExceeded{};
        BpDetail::validateStage(stage);
        const auto normalized=normalizeBranches(stage,context);
        checkpoint();

        std::map<int,int> customerRows,externalRows;
        std::map<DirectedArc,int> positiveRows;
        std::size_t rowCount=0;
        auto nextRow=[&] {
            if(rowCount>=std::size_t(std::numeric_limits<int>::max()))throw ResourceExceeded{};
            return static_cast<int>(rowCount++);
        };
        for(const auto& c:stage.customers)customerRows.emplace(c.id,nextRow());
        for(const auto& k:stage.externalStarts)externalRows.emplace(k.startKey,nextRow());
        for(const auto& decision:normalized.decisions)
            if(const auto* arc=std::get_if<ArcDecision>(&decision);arc&&arc->use&&!positiveRows.contains(arc->arc))
                positiveRows.emplace(arc->arc,nextRow());

        // RouteOpt recoverRCCsInEnum / recoverR1CsInEnum. Only physical,
        // elementary columns survive. Restore full customer coefficients plus
        // the one vehicle numerator belonging to the actual route start.
        const auto mandatory=rowCount;
        struct Row {int id,denominator,rhs;}; // denominator 0: intersecting route.
        std::vector<Row> restored;
        std::vector<std::vector<std::pair<std::size_t,int>>> incidence;
        std::map<int,std::vector<std::pair<std::size_t,int>>> vehicleIncidence;
        if(finalCuts) {
            require(finalCuts->data && &finalCuts->data->stage==&stage,"foreign enumeration cuts");
            validateCutState(*finalCuts,*finalCuts->data);
            incidence.resize(stage.customers.size()+1);
            for(const auto& c:finalCuts->definitions) {
                checkpoint();
                const bool rcc=c.family==Cuts::CutFamily::Rcc;
                if(!rcc && c.rowCount()==1)continue;
                for(auto [start,w]:c.vehicleWeights)vehicleIncidence[start].emplace_back(restored.size(),w);
                for(int j:c.customers)
                    incidence.at(j).emplace_back(restored.size(),rcc?1:Rank1Cuts::multiplier(c,j));
                restored.push_back({nextRow(),rcc?0:c.denominator,rcc?static_cast<int>(c.customers.size())-c.rhs:c.rhs});
            }
            result.recoveredRows=restored.size();
        }
        std::vector<int> sums(restored.size());

        // Empty stage is an exact empty witness, not a solver proof about another domain.
        if(!rowCount) {
            result.witness=validateIntegerRoutes(stage,normalized,{});
            result.status=PoolMipStatus::Feasible;result.message="empty stage witness";
            result.poolLowerBound=0;result.poolOptimal=true;
        } else {
            std::set<std::pair<int,std::vector<int>>> seen;
            std::vector<StageRoute> routes;std::vector<double> costs,values;
            std::vector<int> begins,indices;
            std::vector<bool> covered(rowCount,false);
            routes.reserve(columns.size());costs.reserve(columns.size());begins.reserve(columns.size());
            auto append=[&](int row,double coefficient) {
                if(indices.size()>=options.maxNonzeros)throw ResourceExceeded{};
                indices.push_back(row);values.push_back(coefficient);covered[row]=true;
                result.nonzeros=indices.size();
            };
            for(const auto& column:columns) {
                checkpoint();double cost{};
                try {
                    // Full elementary restrictions, including the positive side. In
                    // particular, ngRouteAllowed alone would omit positive arc rows.
                    cost=IntegerWitnessDetail::routeCost(stage,normalized,column.route);
                } catch(const std::invalid_argument&) {++result.rejectedColumns;continue;}
                if(!seen.emplace(column.route.startKey,column.route.customerSequence).second) {
                    ++result.duplicateColumns;continue;
                }
                begins.push_back(static_cast<int>(indices.size()));
                for(int id:column.route.customerSequence)append(customerRows.at(id),1);
                if(column.route.startKey)append(externalRows.at(column.route.startKey),1);
                if(!positiveRows.empty()) {
                    std::map<int,int> coefficients;
                    for(const auto& arc:routeBranchArcs(column.route,normalized.strategy))
                        if(const auto it=positiveRows.find(arc);it!=positiveRows.end())++coefficients[it->second];
                    for(const auto& [row,count]:coefficients)append(row,static_cast<double>(count));
                }
                if(!restored.empty()) {
                    std::fill(sums.begin(),sums.end(),0);
                    if(auto it=vehicleIncidence.find(column.route.startKey);it!=vehicleIncidence.end())
                        for(const auto& [k,w]:it->second)sums[k]+=w;
                    for(int original:column.route.customerSequence) {
                        const auto j=finalCuts->data->index.at(original);
                        for(const auto& [k,w]:incidence.at(j))sums[k]+=w;
                    }
                    for(std::size_t k=0;k<restored.size();++k) {
                        const auto& row=restored[k];
                        const int value=row.denominator?sums[k]/row.denominator:int(sums[k]!=0);
                        if(value)append(row.id,value);
                    }
                }
                routes.push_back(column.route);costs.push_back(cost);++result.eligibleColumns;
            }
            checkpoint();
            if(std::find(covered.begin(),covered.begin()+mandatory,false)!=covered.begin()+mandatory) {
                result.status=PoolMipStatus::PoolInfeasible;
                result.message="filtered pool misses a mandatory row; not full-node infeasibility";
            } else {
                ModelOwner owner(result,cleanupFailed);owner.create();checkpoint();
                const int rows=static_cast<int>(rowCount),cols=static_cast<int>(routes.size());
                std::vector<int> rowBegins(rowCount,0);
                std::vector<char> senses(rowCount,'E'),types(routes.size(),SOLVER_BINARY);
                std::vector<double> rhs(rowCount,1),lower(routes.size(),0),upper(routes.size(),1);
                if(inspection) {
                    require(std::isfinite(inspection->upper)&&inspection->upper>=0,"invalid inspection threshold");
                    if(!inspection->seeds.empty()) {
                        seen.clear();
                        for(const auto& seed:inspection->seeds) {
                            checkpoint();
                            seen.emplace(seed.route.startKey,seed.route.customerSequence);
                        }
                        for(int j=0;j<cols;++j)
                            upper[j]=seen.contains({routes[j].startKey,routes[j].customerSequence})?1.:0.;
                    }
                }
                for(const auto& row:restored) {
                    senses[row.id]=row.denominator?SOLVER_LESS_EQUAL:SOLVER_GREATER_EQUAL;
                    rhs[row.id]=row.rhs;
                }
                check(owner.solver.addConstraints(rows,0,rowBegins.data(),nullptr,nullptr,senses.data(),rhs.data(),nullptr),"add rows");
                check(owner.solver.addVars(cols,static_cast<int>(indices.size()),begins.data(),indices.data(),values.data(),
                    costs.data(),lower.data(),upper.data(),nullptr,nullptr),"add columns");
                if(inspection) {
                    inspectPool(owner.solver,*inspection,result,costs,begins,indices,values,senses,rhs,upper,begin,limit);
                    check(owner.solver.updateModel(),"final inspected pool");
                    checkpoint();
                }
                // The CPLEX addVars wrapper does not apply vtype: explicitly set it.
                check(owner.solver.setVTypeArray(0,cols,types.data()),"binary types");
                std::vector<char> actualTypes(routes.size());
                check(owner.solver.getVTypeArray(0,cols,actualTypes.data()),"verify binary types");
                require(actualTypes==types,"solver column is not binary");
                check(owner.solver.updateModel(),"update model");checkpoint();
                check(owner.solver.setEnvTimeLimit(std::max(0.0,remaining())),"remaining time limit");
                const auto mipBegin=Clock::now();
                const int optimizeCode=owner.solver.mipOptimize();
                result.mipSeconds=elapsed(mipBegin);
                check(optimizeCode,"optimize");
                int raw{};check(owner.solver.getStatus(&raw),"status");result.rawStatus=raw;
                SolverStatusInfo statusInfo;
                check(owner.solver.getStatusInfo(true,&statusInfo),"MIP status and solution availability");
                const auto classification=classify(statusInfo);result.status=classification.status;
                result.poolOptimal=statusInfo.termination==SolverTermination::Optimal;
                if(permitsBestBound(statusInfo.termination,raw)) {
                    double bound{};
                    check(owner.solver.getMipBestBound(&bound),"restricted pool lower bound");
                    if(std::isfinite(bound)) {
                        if(result.fixedColumns)bound=std::min(bound,inspection->upper);
                        result.poolLowerBound=std::nextafter(bound,-std::numeric_limits<double>::infinity());
                    }
                }
                require(result.status!=PoolMipStatus::Feasible||classification.permitsPrimal,"feasible MIP status without a stored primal");
                if(classification.permitsPrimal) {
                    int count{};check(owner.solver.getSolCount(&count),"solution count");
                    require(count>0,"MIP status permits a primal but none is stored");
                    std::vector<double> x(routes.size());check(owner.solver.getX(0,cols,x.data()),"incumbent values");
                    std::vector<StageRoute> selected;
                    for(std::size_t j=0;j<x.size();++j) {
                        require(std::isfinite(x[j]),"nonfinite binary proposal");
                        require(std::abs(x[j])<=TOLERANCE||std::abs(x[j]-1)<=TOLERANCE,"nonbinary MIP proposal");
                        if(x[j]>=1-TOLERANCE)selected.push_back(routes[j]);
                    }
                    // Audit even when the soft time has expired: the scheduler
                    // retains this owned witness before applying its hard stop.
                    auto witness=validateIntegerRoutes(stage,normalized,selected);
                    double objective{};check(owner.solver.getObjVal(&objective),"incumbent objective");
                    require(std::isfinite(objective)&&std::abs(objective-witness.routeCost)
                        <=TOLERANCE*std::max(1.0,std::abs(witness.routeCost)),"MIP objective differs from independent cost");
                    result.witness=std::move(witness);
                    require(!result.poolLowerBound || *result.poolLowerBound<=result.witness->routeCost+TOLERANCE,
                            "restricted pool lower bound exceeds audited incumbent");
                }
                result.message="restricted pool only; no full-node optimality/infeasibility certificate";
            }
        }
        if(remaining()<=0&&result.status!=PoolMipStatus::Error&&result.status!=PoolMipStatus::ResourceLimit)
            result.status=PoolMipStatus::TimeLimit;
    } catch(const TimeExpired&) {
        result.status=PoolMipStatus::TimeLimit;result.message="pool MIP call budget exhausted";
    } catch(const ResourceExceeded&) {
        result.status=PoolMipStatus::ResourceLimit;result.message="pool MIP column/row/nonzero cap exhausted";
    } catch(const std::bad_alloc&) {
        result.status=PoolMipStatus::ResourceLimit;result.message.clear();
    } catch(const std::exception& error) {
        result.status=PoolMipStatus::Error;result.message=error.what();
    }
    if(cleanupFailed) {
        result.status=PoolMipStatus::Error;result.message="pool MIP solver cleanup reported an error";
    }
    if(result.status==PoolMipStatus::Error || result.status==PoolMipStatus::ResourceLimit) {
        result.poolLowerBound.reset();result.poolOptimal=false;
    }
    result.seconds=elapsed(begin);return result;
}
}
