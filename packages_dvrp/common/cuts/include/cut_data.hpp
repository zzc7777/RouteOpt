/* RouteOpt DVRP, GPL-3.0. Solver-independent cut value types. */
#ifndef ROUTEOPT_DVRP_CUT_DATA_HPP
#define ROUTEOPT_DVRP_CUT_DATA_HPP
#include <cstddef>
#include <vector>
namespace RouteOpt::Cuts {
using CutId = std::size_t; // Stage-session identity, NEVER an LP row index. Zero is reserved.
enum class CutFamily { Rcc };
struct CutDefinition {
    CutId id{};
    CutFamily family{CutFamily::Rcc};
    std::vector<int> customers; // Sorted, unique LOCAL indices 1..n; no source/return.
    int rhs{};
};
}
#endif
