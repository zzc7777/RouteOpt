// Original RouteOpt root separation on a fixed static LP. No DVRP code is linked.
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <stdexcept>
#include "rank1_separation_controller.hpp"
#include "rank1_coefficient_controller.hpp"

namespace {
using namespace RouteOpt;
using namespace RouteOpt::Rank1Cuts;
using Clock = std::chrono::steady_clock;
using Matrix = Eigen::SparseMatrix<double, Eigen::RowMajor>;

void check(int code) {
    if (code != 0) throw std::runtime_error("CPLEX error " + std::to_string(code));
}

// Memory construction may solve a small MIP, even though the master is not needed.
struct Environment {
    Solver solver{};
    Environment() { check(solver.loadEnv(nullptr)); }
    ~Environment() { solver.freeEnv(); }
};

void require(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

std::vector<int> readVector(std::istream& in, int limit) {
    int size;
    require(bool(in >> size) && size >= 0 && size <= limit, "Invalid snapshot vector length");
    std::vector<int> result(size);
    for (auto& v : result) require(bool(in >> v), "Truncated snapshot vector");
    return result;
}

// DVRP stores increasing customer IDs with aligned weights. Original chooseCuts()
// canonicalizes by decreasing multiplier, then decreasing ID, for duplicate lookup.
int restorePlan(const Rank1CutsDataShared& data, std::vector<int>& base,
                std::vector<int> weights, int denominator, int rhs) {
    const int size = static_cast<int>(base.size());
    require(size <= 5 && denominator > 1, "Unsupported Rank-1 size or denominator");
    if (weights.empty()) weights.assign(size, 1);
    require(weights.size() == base.size(), "Wrong Rank-1 multiplier count");
    std::vector<std::pair<int,int>> ranked;
    for (int i = 0; i < size; ++i) ranked.emplace_back(weights[i], base[i]);
    std::sort(ranked.rbegin(), ranked.rend());
    for (int i = 0; i < size; ++i) {
        weights[i] = ranked[i].first;
        base[i] = ranked[i].second;
    }
    for (int plan = 0; plan < 7; ++plan) {
        if (data.getDenominator(size, plan) == denominator && data.getRhs(size, plan) == rhs &&
            data.getMultiplier(size, plan) == weights) return plan;
    }
    throw std::runtime_error("Unsupported old Rank-1 multiplier plan or RHS");
}

bool readSnapshot(std::istream& in, int n, const Rank1CutsDataShared& data, std::vector<R1c>& old) {
    std::string version;
    int mode, maxBase, oldCount;
    long long candidates, updates, active, states, small, nodeLimit, arcLimit, work;
    bool balanced, optimize;
    double violationTolerance, supportTolerance;
    require(bool(in >> version >> mode >> maxBase >> candidates >> updates >> active >> states >> small
                    >> balanced >> nodeLimit >> arcLimit >> optimize >> violationTolerance >> supportTolerance
                    >> work >> oldCount)
            && version == "RANK1_V1" && (mode == 0 || mode == 1) && maxBase == 5 && oldCount >= 0
            && candidates > 0 && updates > 0 && active > 0 && states >= 0 && small >= 0
            && nodeLimit >= 0 && arcLimit >= 0 && work > 0 && violationTolerance == RANK1_TOLERANCE
            && supportTolerance == SOL_X_TOLERANCE, "Invalid or unsupported RANK1_V1 options");
    const bool arc = mode == 1;
    std::set<long long> ids;
    std::set<std::pair<std::vector<int>, int>> bases;
    for (int i = 0; i < oldCount; ++i) {
        long long id;
        int family, rhs, denominator, oldMode, edges;
        bool required;
        require(bool(in >> id >> family >> rhs >> denominator >> oldMode >> required)
                && id > 0 && ids.insert(id).second && (family == 0 || family == 1)
                && (oldMode == 0 || oldMode == 1), "Malformed or duplicate old cut");
        auto base = readVector(in, n);
        auto weights = readVector(in, n);
        const auto memory = readVector(in, n);
        require(!base.empty() && base.front() >= 1 && base.back() <= n &&
                std::adjacent_find(base.begin(), base.end(), std::greater_equal<int>{}) == base.end(),
                "Old cut has a noncanonical base");
        require(bool(in >> edges) && edges >= 0 && edges <= n * (n + 1) / 2, "Invalid arc count");
        R1c cut;
        for (int j = 0; j < edges; ++j) {
            std::pair<int,int> edge;
            require(bool(in >> edge.first >> edge.second) && edge.first >= 1 && edge.first <= edge.second
                    && edge.second <= n && (cut.arc_mem.empty() || edge > cut.arc_mem.back()),
                    "Invalid or duplicate memory edge");
            cut.arc_mem.push_back(edge);
        }
        if (family == 0) continue; // RCC rows are not an input to callRank1.
        require(oldMode == mode && !required && old.size() < MAX_NUM_R1CS_IN_PRICING,
                "Inconsistent old Rank-1 rows");
        if (arc) {
            require(memory.empty(), "Arc row has node memory");
        } else {
            // RouteOpt encodes node memory as a clique over C and its memory vertices.
            require(edges == 0 && !memory.empty() && memory.front() >= 1 && memory.back() <= n &&
                    std::adjacent_find(memory.begin(), memory.end(), std::greater_equal<int>{}) == memory.end() &&
                    std::includes(memory.begin(), memory.end(), base.begin(), base.end()), "Invalid node memory");
            for (std::size_t j = 0; j < memory.size(); ++j)
                for (std::size_t k = j + 1; k < memory.size(); ++k)
                    cut.arc_mem.emplace_back(memory[j], memory[k]);
        }
        const int plan = restorePlan(data, base, weights, denominator, rhs);
        cut.info_r1c = {std::move(base), plan};
        require(bases.insert(cut.info_r1c).second, "Duplicate old weighted Rank-1 base");
        cut.idx_r1c = i; // Non-sentinel identifier only: no master model exists in replay.
        cut.rhs = rhs;
        old.push_back(std::move(cut));
    }
    long long stage, model, node, generation, cutRevision, ngRevision;
    int phase, strategy, decisions;
    bool relaxed;
    double objective;
    require(bool(in >> stage >> model >> objective >> phase >> node >> strategy >> decisions >> generation
                    >> cutRevision >> ngRevision >> relaxed) && std::isfinite(objective)
            && phase == 1 && node == 0 && decisions == 0 && cutRevision >= 0
            && (oldCount == 0 || cutRevision > 0),
            "Expected a root cost LP with a consistent cut revision");
    for (int i = 1; i <= n; ++i) {
        int id;
        require(bool(in >> id) && id == i, "Expected static Solomon numbering");
    }
    int starts, key, location;
    double time, capacity;
    require(bool(in >> starts >> key >> location >> time >> capacity) && starts == 1 && key == 0
            && location == 0 && time == 0 && capacity > 0 && std::isfinite(capacity), "Expected static origin");
    int ngSize;
    require(bool(in >> ngSize) && (ngSize == 0 || ngSize == n + 1), "Invalid ng metadata");
    for (int i = 0; i < ngSize; ++i) {
        std::string bits;
        require(bool(in >> bits) && bits.size() >= n + 1 && bits.find_first_not_of("01") == std::string::npos,
                "Malformed ng metadata");
    }
    require((in >> std::ws).eof(), "Unexpected trailing RANK1_V1 data");
    return arc;
}

void replay(const char* input, const char* output) {
    std::ifstream in(input);
    int n, count;
    if (!(in >> n >> count) || n < 1 || n >= MAX_NUM_CUSTOMERS || count < 1)
        throw std::runtime_error("Expected n and number of route columns");
    std::vector<std::vector<double>> costs(n + 1, std::vector<double>(n + 1));
    for (auto& row : costs)
        for (auto& cost : row)
            if (!(in >> cost) || !std::isfinite(cost) || cost < 0)
                throw std::runtime_error("Invalid distance matrix");

    std::vector<SequenceInfo> columns(count);
    std::vector<double> x(count);
    std::vector<Separation::RouteInfo> support;
    for (int j = 0; j < count; ++j) {
        int key, len;
        if (!(in >> key >> x[j] >> len) || key != 0 || !std::isfinite(x[j]) ||
            x[j] < -TOLERANCE || x[j] > 1 + TOLERANCE || len <= 0)
            throw std::runtime_error("Expected a static origin route at column " + std::to_string(j));
        auto& col = columns[j];
        col.col_seq.resize(len);
        for (auto& customer : col.col_seq)
            if (!(in >> customer) || customer < 1 || customer > n)
                throw std::runtime_error("Invalid customer at column " + std::to_string(j));
        // Original getVertexStates forces forward_pos_used=-1 for undirected edge memory.
        col.forward_concatenate_pos = len - 1;
        if (x[j] > SOL_X_TOLERANCE)
            support.push_back({x[j], col.col_seq, col.forward_concatenate_pos});
    }
    if (support.empty()) throw std::runtime_error("No positive support routes");
    Rank1CutsDataShared data(n + 1);
    std::vector<R1c> old;
    const bool arc = readSnapshot(in, n, data, old);

    Environment env;
    auto& solver = env.solver;
    check(solver.setEnvThreads(1, true));
    check(solver.setEnvOutputFlag(0, true));
    check(solver.setEnvInfUnbdInfo(1, true));
    check(solver.setEnvMIPGap(1e-9, true));
    check(solver.setEnvFeasibilityTol(1e-7, true));
    check(solver.setEnvIntFeasTol(1e-7, true));
    // cvrp_macro.hpp and call_cutting.cpp::configureCutsOptions, before enumeration.
    Separation::Rank1SeparationController separator(data, 5, 150, 100, solver, costs);
    CoefficientGetter::Rank1CoefficientGetter getter(data);
    std::vector<R1c> cuts;
    const auto begin = Clock::now();
    separator.updateInfo(arc ? Separation::MemoryType::ARC_MEMORY : Separation::MemoryType::NODE_MEMORY,
                         arc ? PRICING_HARD_LEVEL::EXTREMELY_HARD : PRICING_HARD_LEVEL::EASY,
                         !arc, support, old);
    separator.separateRank1Cuts(cuts, true, true);
    const auto separated = Clock::now();
    Matrix matrix;
    if (!cuts.empty()) getter.getR1CCoeffs(columns, cuts, nullptr, true, matrix);
    const auto evaluated = Clock::now();

    std::ofstream out(output);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << std::setprecision(17);
    std::map<int, int> sizes;
    for (int i = 0; i < static_cast<int>(cuts.size()); ++i) {
        const auto& [base, plan] = cuts[i].info_r1c;
        const auto size = static_cast<int>(base.size());
        ++sizes[size];
        std::vector<int> weights;
        int denominator, rhs;
        data.getPlanInfo(weights, denominator, rhs, size, plan);
        if (rhs != cuts[i].rhs || weights.size() != base.size())
            throw std::runtime_error("Inconsistent original cut plan");
        double lhs = 0;
        for (Matrix::InnerIterator it(matrix, i); it; ++it) lhs += x[it.col()] * it.value();
        out << denominator << ' ' << rhs << ' ' << lhs - rhs << ' ' << size;
        for (int j = 0; j < size; ++j) out << ' ' << base[j] << ' ' << weights[j];
        out << ' ' << matrix.innerVector(i).nonZeros();
        for (Matrix::InnerIterator it(matrix, i); it; ++it) out << ' ' << it.col() << ' ' << it.value();
        out << '\n';
    }
    out.close();
    std::cout << std::setprecision(9) << (arc ? "original_arc" : "original_node")
              << " customers=" << n << " columns=" << count << " old_lm=" << old.size()
              << " support=" << support.size() << " cuts=" << cuts.size()
              << " separation_seconds=" << std::chrono::duration<double>(separated - begin).count()
              << " coefficients_seconds=" << std::chrono::duration<double>(evaluated - separated).count();
    for (const auto& [size, number] : sizes) std::cout << " size" << size << '=' << number;
    std::cout << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 3) throw std::runtime_error("Usage: original_rank1_replay snapshot.txt cuts.txt");
        replay(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Original Rank-1 replay failed: " << e.what() << '\n';
        return 1;
    }
}
