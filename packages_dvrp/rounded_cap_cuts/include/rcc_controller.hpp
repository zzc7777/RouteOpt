/* RouteOpt DVRP, GPL-3.0. Internal-set RCC only; no separator in C0. */
#ifndef ROUTEOPT_DVRP_RCC_CONTROLLER_HPP
#define ROUTEOPT_DVRP_RCC_CONTROLLER_HPP
#include "cut_data.hpp"
#include <span>
namespace RouteOpt::RCCs {
// Exact integer ceil with checked input range, not floating-point division.
int internalRhs(std::span<const double> demands, double capacity);
bool internalConnection(const Cuts::CutDefinition&, int from, int to);
int internalCoefficient(const Cuts::CutDefinition&, std::span<const int> sequence);
}
#endif
