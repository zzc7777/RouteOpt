/* 
 * Copyright (c) 2025 Zhengzhong (Ricky) You.
 * All rights reserved.
 * Software: RouteOpt
 * License: GPL-3.0
 */

#include "cvrp.hpp"
#include "node.hpp"


namespace RouteOpt::Application::CVRP {
    void BbNode::solveMIP(double ub) {
        int num_col;
        SAFE_SOLVER(solver.getNumCol(&num_col))
        std::vector<char> xtype(num_col, SOLVER_BINARY);
        SAFE_SOLVER(solver.setEnvCutoff(ub + round_up_tolerance))
        SAFE_SOLVER(solver.setEnvFeasibilityTol(FeasibilityTol, false))
        SAFE_SOLVER(solver.setEnvIntFeasTol(IntFeasTol, false))
        SAFE_SOLVER(solver.setVTypeArray(0, num_col, xtype.data()))

        auto eps = TimeSetter::measure([&]() {
            SAFE_SOLVER(solver.mipOptimize())
        });
        printTimeMessage("mip", eps);

        SAFE_SOLVER(solver.setEnvCutoff(SOLVER_INFINITY))

#if SOLVER_TYPE != 1
        // Preserve other backends in this CPLEX-specific correction.
        if_terminate = true;
#endif
    }

    void CVRPSolver::terminateByMIP(BbNode *node) {
        BbNode::regenerateEnumMat(node, nullptr, true, optimal_dual_vector);
        auto col_size = node->getIndexColPool().size();
        auto &deleted_columns_in_enumeration_pool = node->refDeletedColumnsInEnumerationColumnPool();
        std::vector<int> added_cols(col_size);
        int cnt = 0;
        for (int i = 0; i < col_size; ++i) {
            if (deleted_columns_in_enumeration_pool[i])continue;
            added_cols[cnt++] = i;
        }
        added_cols.resize(cnt);
        add_column_controller.addColumnsByInspection(added_cols);

        int num_col;
        int num_row;
        size_t nz;
        SAFE_SOLVER(node->refSolver().getNumCol(&num_col))
        SAFE_SOLVER(node->refSolver().getNumRow(&num_row))
        SAFE_SOLVER(node->refSolver().XgetConstraints(&nz, nullptr, nullptr, nullptr, 0, num_row))

        std::cout << "mip: row= " << num_row << " col= " << num_col << " density= "
                << static_cast<double>(nz) / num_row / num_col * 100 << "%" << std::endl;

        node->solveMIP(ub);

#if SOLVER_TYPE == 1
        CplexMipResult result;
        SAFE_SOLVER(node->refSolver().getMipResult(&result))
        bool validated = false;
        if (result.hasIncumbent) {
            std::vector<double> x(num_col);
            SAFE_SOLVER(node->refSolver().getX(0, num_col, x.data()))
            if (!std::isfinite(result.objective)
                || std::abs(result.objective) >= SOLVER_INFINITY) {
                THROW_RUNTIME_ERROR("non-finite final MIP objective; node not closed");
            }
            std::vector<SequenceInfo> routes;
            for (int i = 0; i < num_col; ++i) {
                if (!std::isfinite(x[i]) || x[i] < -TOLERANCE || x[i] > 1 + TOLERANCE) {
                    THROW_RUNTIME_ERROR("invalid final MIP variable; node not closed");
                }
                if (x[i] > 0.5) routes.push_back(node->getCols().at(i));
            }
            // Check even a non-improving solution: updateIntegerSolution alone
            // only checks route resources when the objective improves the UB.
            bool feasible = false;
            checkSolutionFeasibility(routes, feasible);
            if (!feasible) {
                THROW_RUNTIME_ERROR("final MIP routes are infeasible; node not closed");
            }
            bool integer = false;
            updateIntegerSolution(result.objective, x, node->getCols(), integer, feasible);
            if (!integer || !feasible) {
                THROW_RUNTIME_ERROR("final MIP solution is not integer or feasible; node not closed");
            }
            validated = true;
        }
        const bool proved = cplexMipProvesNoImprovement(result, validated, ub,
                                                       1.0 / pow10_int(transformed_number), TOLERANCE);
        std::cout << "MIP_RESULT status=" << result.rawStatus
                  << " has_incumbent=" << result.hasIncumbent
                  << " objective=" << result.objective
                  << " has_bound=" << result.hasBestBound
                  << " best_bound=" << result.bestBound
                  << " upper_bound=" << ub << " terminate=" << proved << std::endl;
        if (!proved) {
            // No LP continuation is attempted after converting this model to
            // binary variables. Fail closed before the BBT can discard it or
            // print a false LB=UB. A valid incumbent has already been retained.
            std::cout << "MIP_INCOMPLETE incumbent_routes=" << ip_opt_sol.size() << std::endl;
            for (const auto &route: ip_opt_sol) {
                std::cout << "INCUMBENT_ROUTE";
                for (int customer: route) std::cout << ' ' << customer;
                std::cout << std::endl;
            }
            THROW_RUNTIME_ERROR("final CPLEX MIP unresolved; no optimality claim; status="
                                + std::to_string(result.rawStatus));
        }
        node->refIfTerminate() = true;
#else
        int status;
        SAFE_SOLVER(node->refSolver().getStatus(&status))
        if (status == SOLVER_OPTIMAL) {
            double lp_val;
            SAFE_SOLVER(node->refSolver().getObjVal(&lp_val))
            std::vector<double> X(num_col);
            SAFE_SOLVER(node->refSolver().getX(0, num_col, X.data()))
            bool if_integer, if_feasible;
            updateIntegerSolution(lp_val, X, node->getCols(), if_integer, if_feasible);
            if (!if_integer || !if_feasible) {
                THROW_RUNTIME_ERROR("mip solution is not integer or feasible!");
            }
        } else {
            std::cout << "mip status= " << status << std::endl;
        }
#endif
    }
}
