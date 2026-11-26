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
int coefficient(const Cuts::CutDefinition&,std::span<const int> sequence);
std::vector<int> buildMemory(const std::vector<int>& base,const std::vector<int>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
std::vector<int> buildMemory(const Cuts::CutDefinition&,const std::vector<int>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
std::vector<int> selectMemory(const Cuts::CutDefinition&,const std::vector<int>& oldMemory,
    std::span<const Cuts::CutColumnView>,double supportTolerance,Cuts::SeparationWork&);
Cuts::LmSrcSeparationResult separate(int customers,std::span<const Cuts::CutColumnView>,
    std::span<const Cuts::CutDefinition> existing,const Cuts::LmSrcSeparationOptions&,Cuts::SeparationWork&);
}
#endif
