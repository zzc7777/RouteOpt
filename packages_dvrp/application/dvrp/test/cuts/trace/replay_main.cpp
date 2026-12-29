/* DVRP adaptation of RouteOpt. Copyright (c) 2025 Zhengzhong (Ricky) You.
 * License: GPL-3.0. Single-stage diagnostic main for an isolated dvrp_solve build. */
#include "dynamic_controller.hpp"
#include "read_data_controller.hpp"
#include "solver_profile.hpp"
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace RouteOpt::Application::DVRP;
namespace {
void require(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}

std::string environment(const char* name) {
    const char* value = std::getenv(name);
    require(value && *value, std::string("missing ") + name);
    return value;
}

int nonnegative(std::string_view token) {
    int value{};
    const auto end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), end, value);
    require(parsed.ec == std::errc{} && parsed.ptr == end && value >= 0, "invalid integer in replay input");
    return value;
}

std::string readLine(std::istream& history) {
    std::string line;
    require(bool(std::getline(history, line)), "history ended before target snapshot");
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return line;
}

std::string inputLine(const std::string& path, int vehicles, double capacity, int dim) {
    std::ostringstream out;
    out << std::setprecision(17) << "INPUT path=" << std::quoted(path) << " vehicles_metadata=" << vehicles
        << " capacity=" << capacity << " customers=" << dim - 1;
    return out.str();
}

void checkInput(std::istream& history, const std::string& path, int vehicles, double capacity, int dim) {
    const auto line = readLine(history);
    std::istringstream input(line);
    std::string logged;
    input.ignore(std::string_view("INPUT path=").size());
    input >> std::quoted(logged);
    require(input && line == inputLine(logged, vehicles, capacity, dim)
            && std::filesystem::equivalent(path, logged), "history INPUT does not match original instance");
    const auto config = readLine(history);
    require(config.starts_with("CONFIG ") && config.find(" initial_cuts=lm ") != std::string::npos
            && config.find(" search_cutoff=NA ") != std::string::npos
            && readLine(history).starts_with("RUN "), "expected no-cutoff lm history");
}

// Match the production format and precision, including the real next event, fixed cost,
// ordered customer IDs, origin, vehicle identities, commitments, times and capacities.
std::string snapshot(const StageProblem& s, std::optional<double> next) {
    std::ostringstream out;
    out << std::setprecision(17) << "STAGE id=" << s.stageId << " instance=" << std::quoted(s.instanceName)
        << " time=" << s.currentTime << " next_event=";
    if (next) out << *next;
    else out << "NA";
    out << " customers=[";
    for (std::size_t i = 0; i < s.customers.size(); ++i) out << (i ? "," : "") << s.customers[i].id;
    out << "] external_starts=" << s.externalStarts.size() << " fixed_cost=" << s.fixedCostAfterTau
        << " return_x=" << s.returnDepot.location.x << " return_y=" << s.returnDepot.location.y
        << " return_deadline=" << s.returnDepot.deadline << '\n';
    auto start = [&](const StartSpec& k) {
        out << "START stage=" << s.stageId << " key=" << k.startKey << " kind="
            << (k.kind == StartKind::Origin ? "origin" : "external") << " customer=" << k.locationCustomerId
            << " x=" << k.location.x << " y=" << k.location.y << " time=" << k.startTime
            << " remaining_capacity=" << k.remainingCapacity << '\n';
    };
    start(s.originStart);
    for (const auto& k : s.externalStarts) start(k);
    return out.str();
}

StageRoute readRoute(std::string_view line, const std::string& id) {
    const auto prefix = "ROUTE stage=" + id + " start=";
    constexpr std::string_view accepted = " executed=true customers=[";
    require(line.starts_with(prefix) && line.ends_with(']'), "invalid ROUTE at stage " + id);
    line.remove_prefix(prefix.size());
    const auto split = line.find(accepted);
    require(split != line.npos, "unaccepted ROUTE at stage " + id);
    StageRoute route{nonnegative(line.substr(0, split)), {}};
    line.remove_prefix(split + accepted.size());
    line.remove_suffix(1);
    while (!line.empty()) {
        const auto comma = line.find(',');
        route.customerSequence.push_back(nonnegative(line.substr(0, comma)));
        if (comma == line.npos) break;
        line.remove_prefix(comma + 1);
        require(!line.empty(), "trailing comma in ROUTE at stage " + id);
    }
    return route;
}

void replayAccepted(std::istream& history, DynamicController& dynamic, const StageProblem& stage, double next) {
    const auto id = std::to_string(stage.stageId);
    require(readLine(history).starts_with("SOLVE stage=" + id + " status=Optimal executed=true "),
            "expected an accepted optimal SOLVE at stage " + id);
    StageSolution solution{stage.stageId, SolveStatus::Optimal, {}, {}};
    auto line = readLine(history);
    // Diagnostics occur before the contiguous ROUTE block. A stage with no
    // customers and no external vehicle can legitimately have zero routes.
    while (!line.starts_with("ROUTE ") && !line.starts_with("ADVANCE ")) {
        require(!line.starts_with("STAGE ") && !line.starts_with("START ") && !line.starts_with("SOLVE ")
                && !line.starts_with("SUMMARY "), "incomplete history at stage " + id);
        line = readLine(history);
    }
    while (line.starts_with("ROUTE ")) {
        solution.routes.push_back(readRoute(line, id));
        line = readLine(history);
    }
    dynamic.acceptSolution(solution); // Revalidate coverage, starts, capacity, time windows and return.
    const auto before = dynamic.state().cumulativeActualDistance;
    dynamic.advanceTo(next);
    const auto after = dynamic.state();
    std::ostringstream expected;
    expected << std::setprecision(17) << "ADVANCE stage=" << id << " operation=event from=" << stage.currentTime
             << " to=" << after.currentTime << " distance=" << after.cumulativeActualDistance - before
             << " cumulative=" << after.cumulativeActualDistance;
    require(line == expected.str(), "ADVANCE mismatch at stage " + id);
}

StageProblem replay(std::istream& history, DynamicController& dynamic, std::size_t target) {
    for (;;) {
        const auto stage = dynamic.buildStageProblem();
        const auto next = dynamic.nextEventTime();
        const auto id = std::to_string(stage.stageId);
        const auto state = snapshot(stage, next);
        std::istringstream expected(state);
        for (std::string row; std::getline(expected, row); )
            require(readLine(history) == row, "history snapshot mismatch, expected " + row);
        require(readLine(history).starts_with("STAGE_CUTS stage=" + id + " policy=lm options_id="),
                "expected ordinary lm history at stage " + id);
        if (stage.stageId == target) {
            std::cout << state;
            return stage; // Never consume target SOLVE, METRICS or ROUTE.
        }
        require(next.has_value(), "target is beyond the final disclosure");
        replayAccepted(history, dynamic, stage, *next);
    }
}

// Match simulation_controller.cpp::stageOptions, which is private to the production loop.
BpOptions forStage(const SolverProfile& profile, const StageProblem& stage) {
    auto options = profile.options;
    auto& cuts = options.nodeCg.cuts;
    if (profile.initialLm && stage.currentTime == 0) {
        cuts.mode = CutMode::LmSrc;
        cuts.lm.mixedCompact = cuts.lm.mixedOnly = cuts.lm.mixedR1c = false;
    } else if (cuts.lm.mixedOnly && stage.externalStarts.empty()) {
        cuts.mode = CutMode::Off;
        cuts.lm.mixedCompact = cuts.lm.mixedOnly = cuts.lm.mixedR1c = false;
        cuts.management.recheckLmUnion = false;
        options.nodeCg.pricing.backwardCacheBytes = 0;
    }
    const char* policy = cuts.mode == CutMode::Off ? "off" : cuts.lm.mixedOnly ? "mixed_only" :
                         cuts.lm.mixedR1c ? "combined" : "lm";
    std::cout << "STAGE_CUTS stage=" << stage.stageId << " policy=" << policy
              << " options_id=" << solverOptionsId(options) << '\n' << std::flush;
    return options;
}

void solveLog(const BpResult& bp, DynamicController& dynamic) {
    const bool accepted = bp.status == BpStatus::Optimal;
    if (accepted) {
        const auto solution = toStageSolution(bp);
        require(solution.status == SolveStatus::Optimal && bp.incumbent, "inconsistent BP optimum");
        dynamic.acceptSolution(solution); // No further event or finish.
        const auto records = dynamic.records();
        const auto& verified = records.back();
        require(verified.executed && std::abs(verified.routeCost - bp.incumbent->routeCost) <= 1e-6
                && std::abs(verified.totalPlannedCost - bp.incumbent->totalPlannedCost) <= 1e-6,
                "dynamic/BP cost mismatch");
    }
    auto field = [](const char* label, const std::optional<double>& value) {
        std::cout << ' ' << label << '=';
        if (value) std::cout << *value;
        else std::cout << "NA";
    };
    std::cout << "SOLVE stage=" << bp.stageId << " status=" << bpStatusName(bp.status)
              << " executed=" << (accepted ? "true" : "false");
    field("lb", bp.lowerBound);
    field("ub", bp.upperBound);
    field("total_lb", bp.totalLowerBound);
    field("total_ub", bp.totalUpperBound);
    field("abs_gap", bp.absoluteGap);
    field("rel_gap", bp.relativeGap);
    std::cout << " nodes_solved=" << bp.nodesSolved << " seconds=" << bp.seconds
              << " message=" << std::quoted(bp.message) << '\n';
    writeSolverMetrics(std::cout, bp);
    if (bp.incumbent) for (const auto& route : bp.incumbent->routes) {
        std::cout << "ROUTE stage=" << bp.stageId << " start=" << route.startKey
                  << " executed=" << (accepted ? "true" : "false") << " customers=[";
        for (std::size_t i = 0; i < route.customerSequence.size(); ++i)
            std::cout << (i ? "," : "") << route.customerSequence[i];
        std::cout << "]\n";
    }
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
    const auto began = std::chrono::steady_clock::now();
    try {
        std::vector<std::string_view> arguments(argv + 1, argv + argc);
        auto args = parseSolverArguments(arguments);
        const auto& cg = args.profile.options.nodeCg;
        require(!args.profile.options.searchCutoff, "replay forbids --search-cutoff");
        require(args.profile.name == "aligned" && !cg.rmp.relaxCapacity && args.profile.initialLm
                && cg.cuts.mode == CutMode::LmSrc, "use --profile aligned --resource-mode full --initial-cuts lm --cuts lm");
        const auto target = nonnegative(environment("DVRP_TRACE_STAGE"));
        for(const auto* key:{"DVRP_TRACE_CALLS","DVRP_TRACE_MEMORY","DVRP_TRACE_RESIDUE"})
            (void)environment(key);
        std::ifstream history(environment("DVRP_TRACE_HISTORY"));
        require(history.is_open(), "cannot open DVRP_TRACE_HISTORY");
        std::string path, name;
        int vehicles{}, dim{};
        double capacity{};
        std::vector<std::vector<double>> vertices;
        char* readerArgs[]{argv[0], args.file.data()};
        DVRP_ReadDataController reader(2, readerArgs, path, name, vehicles, capacity, dim, vertices);
        checkInput(history, path, vehicles, capacity, dim);
        std::cout << std::setprecision(17) << inputLine(path, vehicles, capacity, dim) << '\n';
        writeEffectiveSolverProfile(std::cout, args.profile, solverBackend());
        writeSolverRunLog(std::cout, args.profile.options);

        DynamicController dynamic(vertices, capacity, name);
        const auto stage = replay(history, dynamic, target);
        history.close();
        const auto options = forStage(args.profile, stage);
        require(bool(std::cout), "snapshot output failed");
        const auto bp = DVRP_BpController{}.solve(stage, options);
        require(bp.stageId == stage.stageId && !bp.searchCutoff, "unexpected BP identity or cutoff");
        solveLog(bp, dynamic);
        std::cout << "WALL seconds=" << std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count()
                  << '\n' << std::flush;
        require(bool(std::cout), "results output failed");
        if (bp.status == BpStatus::Optimal) return 0;
        std::cerr << bpStatusName(bp.status) << " " << bp.message << '\n';
        if (bp.status == BpStatus::Infeasible) return 3;
        if (bp.status == BpStatus::TimeLimit) return 4;
        if (bp.status == BpStatus::NodeLimit || bp.status == BpStatus::ResourceLimit
            || bp.status == BpStatus::IterationLimit) return 5;
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "replay: " << error.what() << '\n';
        return 1;
    }
}
