// Test doubles for exercising the REAL solve_mip.cpp control flow without the
// rest of the BPC algorithm. They do NOT implement a route-feasibility oracle.
#pragma once
#include "cplex_mip_result.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#define SAFE_SOLVER(call) do { if ((call) != 0) throw std::runtime_error("API error"); } while(false);
#define THROW_RUNTIME_ERROR(msg) throw std::runtime_error(msg);

namespace RouteOpt::Application::CVRP {
    constexpr double TOLERANCE=1e-6, FeasibilityTol=1e-7, IntFeasTol=1e-7;
    constexpr double round_up_tolerance=-.1+TOLERANCE, SOLVER_INFINITY=CPX_INFBOUND;
    constexpr char SOLVER_BINARY='B';
    constexpr int transformed_number=1;
    inline double pow10_int(int) { return 10; }
    struct TimeSetter { template<class F> static double measure(F f) { f(); return 0; } };
    inline void printTimeMessage(const char *, double) {}
    struct SequenceInfo { std::vector<int> col_seq{1}; };

    struct FakeSolver {
        CplexMipResult result{101, true, true, 1261.8, 1261.8};
        bool *terminated{};
        double x{1};
        int reads{0};
        int getNumCol(int *n) { *n=1; return 0; }
        int getNumRow(int *n) { *n=1; return 0; }
        int XgetConstraints(size_t *nz, void *, void *, void *, int, int) { *nz=1; return 0; }
        int setEnvCutoff(double) { return 0; }
        int setEnvFeasibilityTol(double, bool) { return 0; }
        int setEnvIntFeasTol(double, bool) { return 0; }
        int setVTypeArray(int, int, char *) { return 0; }
        int mipOptimize() { return 0; }
        int getMipResult(CplexMipResult *r) {
            if (*terminated) throw std::logic_error("node closed before reading result");
            *r=result; return 0;
        }
        int getX(int, int, double *values) {
            if (!result.hasIncumbent) throw std::logic_error("read missing incumbent");
            ++reads; *values=x; return 0;
        }
    };
    struct BbNode {
        bool if_terminate{false};
        FakeSolver solver{};
        std::vector<int> pool{0};
        std::vector<bool> deleted{false};
        std::vector<SequenceInfo> cols{SequenceInfo{}};
        BbNode() { solver.terminated=&if_terminate; }
        void solveMIP(double ub);
        static void regenerateEnumMat(BbNode *, void *, bool, const std::vector<double> &) {}
        const auto &getIndexColPool() const { return pool; }
        auto &refDeletedColumnsInEnumerationColumnPool() { return deleted; }
        auto &refSolver() { return solver; }
        auto &refIfTerminate() { return if_terminate; }
        const auto &getCols() const { return cols; }
    };
    struct CVRPSolver {
        double ub{1262.2};
        bool resourceFeasible{true};
        int updates{0};
        std::vector<double> optimal_dual_vector;
        std::vector<std::vector<int>> ip_opt_sol;
        struct Add { void addColumnsByInspection(const std::vector<int> &) {} } add_column_controller;
        void terminateByMIP(BbNode *node);
        void checkSolutionFeasibility(const std::vector<SequenceInfo> &, bool &feasible) {
            feasible=resourceFeasible;
        }
        void updateIntegerSolution(double value, const std::vector<double> &x,
                                   const std::vector<SequenceInfo> &, bool &integer, bool &feasible) {
            integer=std::abs(x.at(0)-1)<TOLERANCE;
            feasible=resourceFeasible;
            ++updates;
            if (integer && feasible && value<ub) { ub=value; ip_opt_sol={{1}}; }
        }
    };
}
