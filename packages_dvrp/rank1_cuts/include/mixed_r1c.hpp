/* RouteOpt DVRP, GPL-3.0. Weighted customer + external-start rank-1 rows. */
#ifndef ROUTEOPT_DVRP_MIXED_R1C_HPP
#define ROUTEOPT_DVRP_MIXED_R1C_HPP
#include "lm_src_controller.hpp"
namespace RouteOpt::Rank1Cuts::Mixed {
// The controller has validated the local customer indices and start keys.
// The discovery step emits full rows only. The caller retains ownership of
// the columns, revisits inherited rows and applies the common selection quotas.
std::vector<Cuts::LmSrcCandidate> discover(int n,std::span<const Cuts::CutColumnView> nonzero,
    const Cuts::LmSrcSeparationOptions&,Cuts::SeparationWork&,Cuts::SeparationStatistics&);
// Called on an unpublished copy. Keep prior memory and cover all reset conflicts.
bool growMemory(Cuts::CutDefinition&,std::span<const Cuts::CutColumnView> nonzero,
    const Cuts::LmSrcSeparationOptions&,Cuts::SeparationWork&);
int fullCoefficient(const Cuts::CutDefinition&,std::span<const int> sequence,int startKey);
}
#endif
