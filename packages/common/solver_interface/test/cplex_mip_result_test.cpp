// Tests the original solver interface, not the DVRP copy. License: GPL-3.0.
#include "solver.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace RouteOpt;
void require(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
void checked(int code) { require(code == 0, ("CPLEX API error " + std::to_string(code)).c_str()); }

struct Model {
    Solver solver{};
    Model(bool integer = true, double rhs = 1.5, int n = 2) {
        checked(solver.loadEnv(nullptr));
        checked(solver.setEnvOutputFlag(0, true));
        checked(solver.setEnvThreads(1, true));
        std::vector<double> obj(n, 1), lb(n, 0), ub(n, 1), coeff(n, 1);
        std::vector<char> types(n, integer ? 'B' : 'C');
        std::vector<int> indices(n);
        for (int i = 0; i < n; ++i) indices[i] = i;
        checked(solver.newModel("status-test", n, obj.data(), lb.data(), ub.data(),
                                integer ? types.data() : nullptr, nullptr));
        int begin = 0;
        char sense = 'G';
        checked(solver.addConstraints(1, n, &begin, indices.data(), coeff.data(), &sense, &rhs, nullptr));
    }
    ~Model() { solver.freeModel(); solver.freeEnv(); }
};

void classification() {
    require(SOLVER_OPTIMAL == CPX_STAT_OPTIMAL, "LP optimal constant changed");
    require(classifyCplexMipStatus(1).termination == CplexMipTermination::Unresolved, "LP is not MIP");
    require(classifyCplexMipStatus(101).termination == CplexMipTermination::Optimal, "101 lost");
    require(classifyCplexMipStatus(102).termination == CplexMipTermination::OptimalTolerance, "102 exact");
    require(classifyCplexMipStatus(103).termination == CplexMipTermination::InfeasibleOrCutoff, "103 lost");
    for (int raw: {104, 105, 107, 109, 111, 113, 116, 127, 131}) {
        auto status = classifyCplexMipStatus(raw);
        require(status.permitsIncumbent && status.termination == CplexMipTermination::Interrupted,
                "feasible interruption classification");
    }
    for (int raw: {106, 108, 110, 112, 114, 117, 132}) {
        auto status = classifyCplexMipStatus(raw);
        require(!status.permitsIncumbent && status.termination == CplexMipTermination::Interrupted,
                "infeas suffix means no incumbent, not proof of infeasibility");
    }
    for (int raw: {0, 1, 2, 3, 115, 118, 119, 120, 121, 122, 123, 124, 125, 129, 130, 133, 999})
        require(classifyCplexMipStatus(raw).termination == CplexMipTermination::Unresolved,
                "unsafe status accepted");
}

void proof() {
    CplexMipResult r{101, true, true, 1261.8, 1261.8};
    auto closes = [&](bool valid = true, double ub = 1261.8, double step = .1) {
        return cplexMipProvesNoImprovement(r, valid, ub, step, 1e-6);
    };
    require(closes(), "101 should close after update/validation");
    require(!closes(false), "unvalidated solution closed");
    r.hasIncumbent = false; require(!closes(), "missing incumbent closed"); r.hasIncumbent = true;
    r.rawStatus = 102;
    r.bestBound = 1261.71; require(closes(), "objective lattice proof lost");
    r.bestBound = 1261.7; require(!closes(), "102 gap ignored");
    r.bestBound = 1261.700000001; require(!closes(), "roundoff removed genuine improving solution");
    r.bestBound = 1261.79; r.hasBestBound = false; require(!closes(), "missing bound used");
    r.hasBestBound = true;
    for (double b: {CPX_INFBOUND, -CPX_INFBOUND, 1262.0, std::numeric_limits<double>::quiet_NaN()}) {
        r.bestBound = b; require(!closes(), "invalid bound certified");
    }
    r.bestBound = r.objective;
    for (int raw: {1, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116,
                  117, 118, 119, 120, 121, 127, 129, 130, 131, 132, 999}) {
        r.rawStatus = raw; require(!closes(), "non-proof status closed even with matching bound");
    }
    r.rawStatus = 103;
    require(!closes(), "contradictory infeasible-with-incumbent accepted");
    r.hasIncumbent = false; require(closes(false), "cutoff infeasibility did not close");
    require(!closes(false, CPX_INFBOUND), "unbounded UB accepted");
    r = {102, true, true, 40, 39.1}; require(closes(true, 40, 1), "CVRP integer objective lattice");
    r.bestBound = 39; require(!closes(true, 40, 1), "CVRP improving integer rounded away");
    r = {101, true, true, std::numeric_limits<double>::quiet_NaN(), 0};
    require(!closes(), "NaN objective accepted");
}

void realModel(const std::string &mode) {
    Model m(mode != "lp", mode == "infeasible" ? 2.5 : 1.5, mode == "time_limit" ? 500 : 2);
    if (mode == "lp") {
        checked(m.solver.optimize()); int status; double value;
        checked(m.solver.getStatus(&status)); checked(m.solver.getObjVal(&value));
        require(status == SOLVER_OPTIMAL && std::abs(value - 1.5) < 1e-8, "LP regression");
        CplexMipResult r; checked(m.solver.getMipResult(&r));
        require(!r.hasIncumbent && !r.hasBestBound, "LP query leaks into MIP result");
        return;
    }
    if (mode == "cutoff") checked(m.solver.setEnvCutoff(1.9));
    if (mode == "time_limit") {
        // Nontrivial covering rows prevent a tiny model from being completely
        // solved before the zero-time check (a valid CPLEX behavior).
        std::vector<int> indices(500);
        std::vector<double> coeff(500);
        unsigned seed = 20261115;
        for (int row = 0; row < 80; ++row) {
            double rhs = 0;
            for (int i = 0; i < 500; ++i) {
                seed = seed * 1664525u + 1013904223u;
                indices[i] = i;
                coeff[i] = 1 + seed % 100;
                rhs += coeff[i] / 2;
            }
            int begin = 0;
            char sense = 'G';
            checked(m.solver.addConstraints(1, 500, &begin, indices.data(), coeff.data(),
                                            &sense, &rhs, nullptr));
        }
        checked(CPXsetintparam(m.solver.env, CPXPARAM_Preprocessing_Presolve, 0));
        checked(m.solver.setEnvTimeLimit(0));
    }
    checked(m.solver.mipOptimize());
    CplexMipResult r;
    checked(m.solver.getMipResult(&r));
    std::cout << "raw_status=" << r.rawStatus << " incumbent=" << r.hasIncumbent
              << " objective=" << r.objective << " bound=" << r.bestBound << '\n';
    if (mode == "mip") {
        require(r.rawStatus == 101 && r.hasIncumbent && r.hasBestBound, "real MIP optimal status");
        double x[2]; checked(m.solver.getX(0, 2, x));
        require(std::abs(r.objective - 2) < 1e-8 && std::abs(x[0] - 1) < 1e-8
                && std::abs(x[1] - 1) < 1e-8, "real integer solution");
        require(cplexMipProvesNoImprovement(r, true, 2, .1, 1e-6), "real optimal not closed");
    } else if (mode == "time_limit") {
        // CPLEX may find a trivial feasible solution before checking time=0.
        // Both outcomes are legitimate actual time limits; neither closes.
        require(r.rawStatus == 107 || r.rawStatus == 108, "expected genuine time limit");
        require(r.hasIncumbent == (r.rawStatus == 107), "time-limit incumbent mismatch");
        require(!cplexMipProvesNoImprovement(r, r.hasIncumbent, 3, .1, 1e-6),
                "real timeout incorrectly closed");
    } else {
        require(r.rawStatus == 103 && !r.hasIncumbent, "infeasible/cutoff result");
        require(cplexMipProvesNoImprovement(r, false, 2, .1, 1e-6), "no improvement not certified");
    }
}

int main(int argc, char **argv) {
    try {
        require(argc == 2, "expected test case");
        const std::string mode = argv[1];
        if (mode == "classification") classification();
        else if (mode == "proof") proof();
        else if (mode == "repeat") {
            for (int i = 0; i < 8; ++i) {
                realModel("cutoff"); realModel("mip"); realModel("lp");
            }
        } else realModel(mode);
        return 0;
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
