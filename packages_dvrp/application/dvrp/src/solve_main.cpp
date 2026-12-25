/* DVRP adaptation of RouteOpt. Copyright (c) 2025 Zhengzhong (Ricky) You.
 * License: GPL-3.0. Independent solving CLI; the reader-only main is unchanged. */
#include "simulation_controller.hpp"
#include "read_data_controller.hpp"
#include "solver_profile.hpp"
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace RouteOpt::Application::DVRP;
namespace {
void help() {
    std::cout << "Usage: dvrp_solve <instance.txt> --branching rf|arc --pricing plain|bucket\n"
                 "       Additional branching: arc-undirected, arc-aggregate, arc-undirected-aggregate\n"
                 "                  [--stage-seconds N] [--max-nodes N]\n"
                 "                  [--pricing-direction forward|bidirectional] (default: forward; arc strategies only for bidirectional)\n"
                 "       dvrp_solve <instance.txt> --profile baseline|aligned [overrides]\n"
                 "Profiles: legacy preserves the old defaults; baseline is the static-gap configuration;\n"
                 "          aligned is an explicitly labelled tuning candidate, not a speed guarantee.\n"
                 "Overrides: --ng on|off --ng-size N --cuts off|rcc|lm|both --cut-scope root|tree\n"
                 "           --ng-adaptive on|off (support reduction, bound recovery and timed rollback)\n"
                 "           --bidirectional-heuristics on|off (Cost LIGHT/HEAVY, configured split)\n"
                 "           --max-labels N --batch-size N --bucket-count N --lm-quota N\n"
                 "           --exact-batch-size N (EXACT per-start supply cap; default inherits --batch-size)\n"
                 "           --cut-rounds N --cut-work N --cut-updates N --cut-management on|off\n"
                 "           --cut-schedule legacy|routeopt --domain-updates on|off (aligned rev10: routeopt/on)\n"
                 "           --root-cuts on|off (candidate root strengthening schedule)\n"
                 "           --root-cut-rounds N --root-cut-updates N --root-cut-work N\n"
                 "           --root-lm-quota N --root-lm-states N --root-repricing-seconds N\n"
                 "           --stabilization on|off --pool-mip on|off --safe-arcs on|off\n"
                 "           --softbox on|off (bounded LP perturbations; removed before EXACT)\n"
                 "           --resource-mode single|full (single: time labels, capacity rows/lazy RCC repair)\n"
                 "           --column-lifecycle on|off (repeated LP cleanup and live-route catalog)\n"
                 "           --enumeration on|off (complete improving-route enumeration and final MIP)\n"
                 "           --branch-testing off|history|fixed|bkf --lp-reuse off|basis|full\n"
                 "           --lm-scope shared|per-start (per-start: aligned bidirectional bucket pricing)\n"
                 "           --initial-cuts lm (ordinary lm-SRC at time zero, --cuts applies afterwards)\n"
                 "           --mixed-r1c off|on|only (on: add mixed rows, only: mixed rows alone)\n"
                 "           only requires --cuts lm --resource-mode full; mixed modes imply per-start\n"
                 "           --mixed-pairs N --mixed-width N --mixed-updates N (default 8/32/8)\n"
                 "           --mixed-selection compact (optional, only with --mixed-r1c only)\n"
                 "           --lm-retirement dual|union (default dual; union rechecks per-start lm cuts before removal)\n"
                 "           --lm-memory node|arc --shrink-memory on|off --heuristic-pricing on|off\n"
                 "           --early-supply on|off --early-batch on|off --inherit-routes on|off\n"
                 "           --heuristic-restart on|off (resume quota-deferred supply after productive EXACT)\n"
                 "           --cache-buckets on|off --share-backward on|off\n"
                 "           --backward-cache off|on (per-start physical extension reuse, default off)\n"
                 "           --join-bounds on|off --split-resource time|capacity (capacity requires full resources)\n"
                 "           --visit-dominance on|off (EXACT ng, only with a resource length certificate)\n"
                 "           --node-seconds N --lp-seconds N --pricing-seconds N\n"
                 "           --search-cutoff N (strict route-cost improvement threshold, NOT an incumbent)\n"
                 "       dvrp_solve --help\n"
                 "Legacy defaults: 60 seconds and 10000 node CG calls PER STAGE; component budgets also apply.\n"
                 "Named profiles default to 300 seconds; --stage-seconds also aligns their nested time limits.\n"
                 "Timeout stops even with an incumbent. No customer truncation or implicit known upper bound.\n"
                 "CutoffReached without a verified optimum stops the dynamic simulation; it does not dispatch vehicles.\n"
                 "Exit: 0 completed/help, 1 input/runtime/error, 2 arguments, 3 stage infeasible,\n"
                 "      4 time limit, 5 node/resource/iteration limit.\n";
}
const char* solverBackend() {
#if defined(SOLVER_TYPE) && SOLVER_TYPE == 1
    return "CPLEX";
#elif defined(SOLVER_TYPE) && SOLVER_TYPE == 0
    return "GUROBI";
#else
    return "UNCONFIGURED";
#endif
}
}
int main(int argc, char** argv) {
    const auto began=std::chrono::steady_clock::now();
    if(argc==2 && std::string_view(argv[1])=="--help") { help(); std::cout.flush(); return std::cout ? 0 : 1; }
    SolverArguments args;
    try {
        std::vector<std::string_view> arguments;
        for(int i=1;i<argc;++i)arguments.emplace_back(argv[i]);
        args=parseSolverArguments(arguments);
    }
    catch(const std::invalid_argument& e) { std::cerr << e.what() << '\n'; help(); return 2; }
    try {
        std::string path,name; int vehicles=0,dim=0; double capacity=0;
        std::vector<std::vector<double>> vertices;
        char* readerArgs[]{argv[0],args.file.data()};
        DVRP_ReadDataController reader(2,readerArgs,path,name,vehicles,capacity,dim,vertices);
        std::cout << std::setprecision(17) << "INPUT path=" << std::quoted(path) << " vehicles_metadata=" << vehicles
                  << " capacity=" << capacity << " customers=" << dim-1 << '\n';
        writeEffectiveSolverProfile(std::cout,args.profile,solverBackend());
        std::cout.flush(); if(!std::cout)throw std::runtime_error("input summary output failed");
        DynamicController dynamic(vertices,capacity,name);
        auto result=DVRP_SimulationController{}.run(std::move(dynamic),args.profile.options,&std::cout,args.profile.initialLm);
        if(result.status!=SimulationStatus::Completed)std::cerr << result.message << '\n';
        std::cout << "WALL seconds=" << std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count() << '\n';
        std::cout.flush(); if(!std::cout)throw std::runtime_error("final output failed");
        return simulationExitCode(result);
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
