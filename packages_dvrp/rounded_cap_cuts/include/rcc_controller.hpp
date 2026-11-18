/* RouteOpt DVRP, GPL-3.0. Internal-set RCC and bounded CVRPSEP candidate generation. */
#ifndef ROUTEOPT_DVRP_RCC_CONTROLLER_HPP
#define ROUTEOPT_DVRP_RCC_CONTROLLER_HPP
#include "cut_data.hpp"
#include <span>
namespace RouteOpt::RCCs {
// Exact integer ceil with checked input range, not floating-point division.
int internalRhs(std::span<const double> demands, double capacity);
bool internalConnection(const Cuts::CutDefinition&, int from, int to);
int internalCoefficient(const Cuts::CutDefinition&, std::span<const int> sequence);
struct RccProjection {
    // Index zero unused. The virtual depot is n+1. Unique undirected edges.
    std::vector<int> tail{0}, head{0};
    std::vector<double> value{0};
};
RccProjection projectFlows(int n,std::span<const Cuts::CutColumnView>,Cuts::SeparationWork&);
Cuts::RccSeparationResult separateRcc(std::span<const double> demands,double capacity,
    std::span<const Cuts::CutColumnView>,std::span<const Cuts::CutDefinition> existing,
    const Cuts::RccSeparationOptions&,Cuts::SeparationWork&);
}
#endif
