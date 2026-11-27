// Original RouteOpt regression, GPL-3.0. Executes the production method with
// real CPLEX; only the precomputed edge-to-column map is supplied by a fixture.
#include "solver.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace RouteOpt::Application::CVRP {
    struct PairHasher {
        std::size_t operator()(const std::pair<int, int>& p) const {
            return std::hash<int>{}(p.first) ^ (std::hash<int>{}(p.second) << 1);
        }
    };
    struct BbNode {
        Solver solver{};
        std::unordered_map<std::pair<int, int>, std::vector<std::pair<int, double>>, PairHasher> edge_col_map;
        void obtainBrcMap() {} // Already prepared below; not a route-map oracle.
        void obtainColIdxNotAllowByEdge(const std::pair<int, int>& edge, std::vector<int>& columns);
    };
    // Generated directly from call_branching.hpp at CMake configure time.
    #include "branch_rows_method.inc"
}

namespace {
    using RouteOpt::Application::CVRP::BbNode;
    void require(bool ok, const char* text) {
        if (!ok) throw std::runtime_error(text);
    }
    void checked(int rc) {
        if (rc != 0) throw std::runtime_error("CPLEX error " + std::to_string(rc));
    }
    struct Fixture {
        BbNode node;
        bool envLoaded = false, modelLoaded = false;
        Fixture() {
            try {
                checked(node.solver.loadEnv(nullptr)); envLoaded = true;
                checked(node.solver.setEnvOutputFlag(0, true));
                checked(node.solver.setEnvThreads(1, true));
                double obj[5]{}, lb[5]{}, ub[5]{1, 1, 1, 1, 1};
                checked(node.solver.newModel("branch-rows", 5, obj, lb, ub, nullptr, nullptr));
                modelLoaded = true;
                // The 4 rows have 2, 5, 0, 1 nonzeros; no optimization required.
                int begin[4]{0, 2, 7, 7};
                int index[8]{0, 1, 0, 1, 2, 3, 4, 4};
                double value[8]{1, 1, 1, 1, 1, 1, 1, 1};
                char sense[4]{'E', 'E', 'E', 'E'};
                double rhs[4]{1, 1, 0, 1};
                checked(node.solver.addConstraints(4, 8, begin, index, value, sense, rhs, nullptr));
                node.edge_col_map[{1, 2}] = {{0, 1}, {1, 1}};
                node.edge_col_map[{2, 1}] = {{0, 1}, {1, 1}};
                node.edge_col_map[{0, 2}] = {{0, 1}};
                node.edge_col_map[{1, 4}] = {{1, 1}};
            } catch (...) { release(); throw; }
        }
        void release() {
            if (modelLoaded) { node.solver.freeModel(); modelLoaded = false; }
            if (envLoaded) { node.solver.freeEnv(); envLoaded = false; }
        }
        ~Fixture() { release(); }
        void check(std::pair<int, int> edge, std::vector<int> expected) {
            std::vector<int> columns{999}; // Must be replaced, not appended.
            node.obtainColIdxNotAllowByEdge(edge, columns);
            require(columns == expected, "wrong forbidden-column set");
        }
    };
}

int main(int argc, char** argv) {
    try {
        require(argc == 2, "expected test case");
        Fixture f;
        const std::string mode = argv[1];
        if (mode == "growing") f.check({1, 2}, {2, 3, 4});
        else if (mode == "shrinking") f.check({2, 1}, {2, 3, 4});
        else if (mode == "depot") f.check({0, 2}, {1, 2, 3, 4});
        else if (mode == "empty") { f.check({0, 3}, {}); f.check({1, 3}, {0, 1}); }
        else if (mode == "empty_first") f.check({3, 4}, {4});
        else if (mode == "repeat") {
            for (int i = 0; i < 100; ++i) {
                f.check({1, 2}, {2, 3, 4}); f.check({2, 1}, {2, 3, 4});
                f.check({0, 2}, {1, 2, 3, 4}); f.check({3, 4}, {4});
                f.check({0, 3}, {}); f.check({1, 4}, {0, 4});
            }
        } else throw std::runtime_error("unknown test case");
        std::cout << "PASS " << mode << '\n';
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
