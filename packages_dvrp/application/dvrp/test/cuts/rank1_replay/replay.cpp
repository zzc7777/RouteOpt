// RANK1_V1 snapshot from c203_trace_patch.py. Replays only the separation kernel.
#include "lm_src_controller.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace {
using namespace RouteOpt;
using namespace RouteOpt::Cuts;
using Clock = std::chrono::steady_clock;

void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

std::vector<int> sequence(std::istream& in) {
    int length;
    require(bool(in >> length) && length >= 0, "Invalid vector length");
    std::vector<int> values(length);
    for (auto& value : values) require(bool(in >> value), "Truncated vector");
    return values;
}

CutDefinition readCut(std::istream& in) {
    CutDefinition c;
    int family, mode, arcs;
    require(bool(in >> c.id >> family >> c.rhs >> c.denominator >> mode >> c.requiredForFeasibility)
            && (family == 0 || family == 1) && (mode == 0 || mode == 1), "Invalid old cut");
    c.family = static_cast<CutFamily>(family);
    c.memoryMode = static_cast<LmMemoryMode>(mode);
    c.customers = sequence(in);
    c.multipliers = sequence(in);
    c.memory = sequence(in);
    require(bool(in >> arcs) && arcs >= 0, "Invalid arc count");
    c.arcMemory.resize(arcs);
    for (auto& [a,b] : c.arcMemory) require(bool(in >> a >> b), "Truncated arc memory");
    return c;
}

// Recompute coefficients independently by flooring each remembered segment,
// including zero-weight columns. Do not use production advance() or coefficient().
void auditAndWrite(std::ostream& out, int n, const LmSrcCandidate& candidate,
                   std::span<const CutColumnView> columns, double tolerance) {
    const auto& c = candidate.definition;
    std::vector<int> weights(n + 1);
    std::vector<bool> remembered(n + 1);
    for (int i : c.memory) remembered.at(i) = true;
    for (std::size_t j = 0; j < c.customers.size(); ++j)
        weights.at(c.customers[j]) = c.multipliers.empty() ? 1 : c.multipliers.at(j);
    require(c.denominator > 0, "Invalid denominator");
    std::vector<std::pair<std::size_t,int>> nonzero;
    long double lhs = 0;
    for (std::size_t j = 0; j < columns.size(); ++j) {
        int previous = 0, segment = 0, value = 0;
        for (int i : columns[j].customers) {
            const bool keep = c.memoryMode == LmMemoryMode::Node ? remembered.at(i) :
                std::binary_search(c.arcMemory.begin(), c.arcMemory.end(),
                                   std::pair{std::min(previous,i), std::max(previous,i)});
            if (!keep) {
                value += segment / c.denominator;
                segment = 0;
            }
            segment += weights.at(i);
            previous = i;
        }
        value += segment / c.denominator;
        if (value) nonzero.emplace_back(j, value);
        lhs += static_cast<long double>(columns[j].weight) * value;
    }
    const double violation = static_cast<double>(lhs - c.rhs);
    require(violation > tolerance && std::abs(violation - candidate.violation) <= 1e-10,
            "Independent limited-memory violation audit failed");
    out << c.denominator << ' ' << c.rhs << ' ' << violation << ' ' << c.customers.size();
    for (int i : c.customers) out << ' ' << i << ' ' << weights.at(i);
    out << ' ' << nonzero.size();
    for (auto [j, value] : nonzero) out << ' ' << j << ' ' << value;
    out << '\n';
}

int replay(const char* input, const char* output, bool legacy, double seconds) {
    std::ifstream in(input);
    int n, count;
    require(bool(in >> n >> count) && n > 0 && count > 0, "Invalid snapshot header");
    std::vector<std::vector<double>> distances(n + 1, std::vector<double>(n + 1));
    for (auto& row : distances)
        for (auto& d : row) require(bool(in >> d) && std::isfinite(d) && d >= 0, "Invalid distance");
    std::vector<std::vector<int>> routes(count);
    std::vector<CutColumnView> views(count);
    for (int j = 0; j < count; ++j) {
        int start;
        require(bool(in >> start >> views[j].weight) && start >= 0, "Invalid column");
        routes[j] = sequence(in);
        views[j].customers = routes[j]; // Start keys are not customer rows.
    }
    std::string format;
    int mode, oldCount;
    LmSrcSeparationOptions o;
    SeparationWork work;
    require(bool(in >> format >> mode >> o.maxBaseSize >> o.maxCandidates >> o.maxUpdates
                    >> o.maxActiveCuts >> o.maxStatesPerCustomer >> o.smallFamilyUpdates
                    >> o.balancedSelection >> o.maxMemory >> o.maxArcMemory >> o.optimizeMemory
                    >> o.violationTolerance >> o.supportTolerance >> work.budget.maxWork >> oldCount)
            && format == "RANK1_V1" && (mode == 0 || mode == 1) && oldCount >= 0, "Invalid RANK1_V1 options");
    o.memoryMode = static_cast<LmMemoryMode>(mode);
    std::vector<CutDefinition> existing;
    for (int i = 0; i < oldCount; ++i) existing.push_back(readCut(in));
    // The remaining LP/domain metadata is provenance, not a separator input.
    // Compare the two production profiles on exactly the same LP, including a
    // pre-revision-6 capture. Only the search/selection settings are overridden.
    o.routeOptCandidates = !legacy;
    o.maxCandidates = o.maxUpdates = legacy ? 250 : 1998;
    o.smallFamilyUpdates = legacy ? 150 : 0;
    o.balancedSelection = legacy;
    const auto support = std::count_if(views.begin(), views.end(),
        [&](const auto& v) {return !v.customers.empty() && v.weight>o.supportTolerance &&
            (legacy || o.memoryMode==LmMemoryMode::Node || (v.weight>=1e-3 && v.weight<=1.-1e-3));});
    const auto begin = Clock::now();
    work.budget.deadline = begin + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
    const auto result = Rank1Cuts::separate(n, views, existing, o, work, &distances);
    const auto end = Clock::now();
    const auto status = end >= work.budget.deadline ? SeparationStatus::TimeLimit : result.status;
    const auto& s = result.statistics;
    std::cout << std::setprecision(9) << (legacy ? "legacy" : "aligned")
              << " mode=" << mode << " customers=" << n << " columns=" << count
              << " support=" << support << " old=" << oldCount << " status=" << int(status)
              << " candidates=" << o.maxCandidates << " updates=" << o.maxUpdates
              << " small=" << o.smallFamilyUpdates << " balanced=" << o.balancedSelection
              << " cuts=" << (usableLmBatch(status) ? result.candidates.size() : 0)
              << " separation_seconds=" << std::chrono::duration<double>(end - begin).count()
              << " work=" << work.used << " generated=" << s.generated << " fullViolated=" << s.fullViolated
              << " highSeeds=" << s.highSeeds << " highEvaluations=" << s.highEvaluations
              << " highPermutations=" << s.highPermutations << " highMoves=" << s.highMoves
              << " memoryCalls=" << s.memoryCalls << " selections=" << s.selections
              << " highSeconds=" << s.highSeconds << " memorySeconds=" << s.memorySeconds
              << " selectionSeconds=" << s.selectionSeconds << " verificationSeconds=" << s.verificationSeconds
              << std::endl;
    if (!usableLmBatch(status)) {
        std::cerr << "No batch published: " << result.message << '\n';
        return status == SeparationStatus::TimeLimit ? 2 : 1;
    }
    std::ostringstream rows;
    rows << std::setprecision(17);
    std::map<std::size_t,int> sizes;
    const auto audit = Clock::now();
    for (const auto& c : result.candidates) {
        auditAndWrite(rows, n, c, views, o.violationTolerance);
        ++sizes[c.definition.customers.size()];
    }
    const auto audited = Clock::now();
    std::ofstream out(output);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << rows.str();
    out.close();
    std::cout << "audit_seconds=" << std::chrono::duration<double>(audited - audit).count();
    for (const auto& [size, number] : sizes) std::cout << " size" << size << '=' << number;
    std::cout << '\n';
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc >= 3, "Usage: dvrp_rank1_replay snapshot.txt cuts.txt [--legacy] [--seconds N]");
        bool legacy = false;
        double seconds = 30;
        for (int i = 3; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--legacy") legacy = true;
            else if (arg == "--seconds" && i + 1 < argc) seconds = std::stod(argv[++i]);
            else throw std::runtime_error("Unknown or incomplete option: " + arg);
        }
        require(seconds > 0 && seconds <= 1800, "Expected seconds in (0,1800]");
        return replay(argv[1], argv[2], legacy, seconds);
    } catch (const std::exception& e) {
        std::cerr << "DVRP Rank-1 replay failed: " << e.what() << '\n';
        return 1;
    }
}
