/* RouteOpt DVRP, GPL-3.0. Adapted from rank1_cuts/separation and chg_rc_getter.
 * Node memory automaton and construction: Pecin et al. (2017), Algorithms 1/2. */
#ifndef ROUTEOPT_DVRP_LM_SRC_CONTROLLER_HPP
#define ROUTEOPT_DVRP_LM_SRC_CONTROLLER_HPP
#include "cut_data.hpp"
namespace RouteOpt::Rank1Cuts {
struct MultiplierPlan { std::vector<int> multipliers; int denominator; };
std::vector<MultiplierPlan> defaultPlans(int size);
std::vector<int> key(const Cuts::CutDefinition&);
int multiplier(const Cuts::CutDefinition&,int customer);
void validate(const Cuts::CutDefinition&,int customerCount);
bool advance(const Cuts::CutDefinition&,unsigned char& residue,int customer);
// Arc mode resets on a missing UNDIRECTED incoming edge, then adds the target's
// base weight, including on C->C. The 3-argument overload is Node-only.
bool advance(const Cuts::CutDefinition&,unsigned char& residue,int from,int to);
int coefficient(const Cuts::CutDefinition&,std::span<const int> sequence);
// Project by stable start identity. A mixed row also needs the vehicle numerator.
int coefficient(const Cuts::CutDefinition&,std::span<const int> sequence,int startKey);
int coefficient(const Cuts::CutDefinition&,std::span<const int> sequence,int startKey,Cuts::SeparationWork&);
// Retirement diagnostic only. Never install this union in the RMP or in pricing.
long double unionLhs(const Cuts::CutDefinition&,std::span<const Cuts::CutColumnView>,Cuts::SeparationWork&);
// Extend one converted cut with one already sorted support batch. False means
// the local arc search could not preserve all full coefficients.
bool extendArcMemory(Cuts::CutDefinition&,std::span<const Cuts::CutColumnView>,Cuts::SeparationWork&);
std::vector<int> buildMemory(const std::vector<int>& base,const std::vector<int>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
std::vector<int> buildMemory(const Cuts::CutDefinition&,const std::vector<int>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
std::vector<int> selectMemory(const Cuts::CutDefinition&,const std::vector<int>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
std::vector<std::pair<int,int>> buildArcMemory(const Cuts::CutDefinition&,
    const std::vector<std::pair<int,int>>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
std::vector<std::pair<int,int>> selectArcMemory(const Cuts::CutDefinition&,
    const std::vector<std::pair<int,int>>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
// Preserve the CURRENT coefficient of every strictly nonzero LP column (including
// tiny negative weights). Cancellation throws; neither input nor a partial copy is published.
Cuts::CutDefinition reduceMemory(const Cuts::CutDefinition&,
    std::span<const Cuts::CutColumnView>,Cuts::SeparationWork&);
Cuts::LmSrcSeparationResult separate(int customers,std::span<const Cuts::CutColumnView>,
    std::span<const Cuts::CutDefinition> existing,const Cuts::LmSrcSeparationOptions&,Cuts::SeparationWork&,
    const std::vector<std::vector<double>>* distances=nullptr);
}
#endif
