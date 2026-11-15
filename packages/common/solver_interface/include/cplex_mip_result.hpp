/*
 * RouteOpt CPLEX final-MIP result handling.
 * License: GPL-3.0 (same as the surrounding RouteOpt solver interface).
 */
#ifndef ROUTE_OPT_CPLEX_MIP_RESULT_HPP
#define ROUTE_OPT_CPLEX_MIP_RESULT_HPP

#include <ilcplex/cplex.h>
#include <cmath>
#include <limits>

namespace RouteOpt {
    enum class CplexMipTermination {
        Optimal, OptimalTolerance, InfeasibleOrCutoff, Interrupted, Unresolved
    };

    struct CplexMipStatus {
        CplexMipTermination termination{CplexMipTermination::Unresolved};
        bool permitsIncumbent{false};
    };

    // For CPXmipopt only: LP, populate and feasibility-relaxation statuses
    // deliberately do not certify this integer optimization problem.
    inline CplexMipStatus classifyCplexMipStatus(int status) {
        switch (status) {
            case CPXMIP_OPTIMAL: return {CplexMipTermination::Optimal, true};
            case CPXMIP_OPTIMAL_TOL: return {CplexMipTermination::OptimalTolerance, true};
            case CPXMIP_INFEASIBLE: return {CplexMipTermination::InfeasibleOrCutoff, false};
            case CPXMIP_SOL_LIM:
            case CPXMIP_NODE_LIM_FEAS:
            case CPXMIP_TIME_LIM_FEAS:
            case CPXMIP_DETTIME_LIM_FEAS:
            case CPXMIP_MEM_LIM_FEAS:
            case CPXMIP_ABORT_FEAS:
            case CPXMIP_FAIL_FEAS:
            case CPXMIP_FAIL_FEAS_NO_TREE:
            case CPXMIP_FEASIBLE:
                return {CplexMipTermination::Interrupted, true};
            case CPXMIP_NODE_LIM_INFEAS:
            case CPXMIP_TIME_LIM_INFEAS:
            case CPXMIP_DETTIME_LIM_INFEAS:
            case CPXMIP_MEM_LIM_INFEAS:
            case CPXMIP_ABORT_INFEAS:
            case CPXMIP_FAIL_INFEAS:
            case CPXMIP_FAIL_INFEAS_NO_TREE:
                return {CplexMipTermination::Interrupted, false};
            default: return {};
        }
    }

    struct CplexMipResult {
        int rawStatus{0};
        bool hasIncumbent{false};
        bool hasBestBound{false};
        double objective{std::numeric_limits<double>::quiet_NaN()};
        double bestBound{std::numeric_limits<double>::quiet_NaN()};
    };

    // Minimization only. The caller must have supplied all remaining columns,
    // and the cutoff must preserve every solution improving upperBound on the
    // objective lattice. This is not a general restricted-master proof.
    inline bool cplexMipProvesNoImprovement(const CplexMipResult &result,
                                           bool incumbentValidated, double upperBound,
                                           double objectiveStep, double tolerance) {
        const auto status = classifyCplexMipStatus(result.rawStatus);
        if (!std::isfinite(upperBound) || std::abs(upperBound) >= CPX_INFBOUND
            || !std::isfinite(objectiveStep) || objectiveStep <= 0
            || !std::isfinite(tolerance) || tolerance < 0) return false;
        if (status.termination == CplexMipTermination::InfeasibleOrCutoff)
            return !result.hasIncumbent;
        if (!result.hasIncumbent || !incumbentValidated
            || !std::isfinite(result.objective) || std::abs(result.objective) >= CPX_INFBOUND)
            return false;
        if (status.termination == CplexMipTermination::Optimal) return true;
        if (status.termination != CplexMipTermination::OptimalTolerance
            || !result.hasBestBound || !std::isfinite(result.bestBound)
            || std::abs(result.bestBound) >= CPX_INFBOUND
            || result.bestBound > result.objective + tolerance) return false;
        // Subtract the existing feasibility tolerance before rounding upward,
        // so tiny floating-point noise cannot remove a genuine lattice value.
        const double roundedBound = std::ceil((result.bestBound - tolerance) / objectiveStep)
                                    * objectiveStep;
        return roundedBound >= upperBound - tolerance;
    }
}
#endif
