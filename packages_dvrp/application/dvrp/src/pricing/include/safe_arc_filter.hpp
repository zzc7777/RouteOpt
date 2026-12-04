/* RouteOpt DVRP, GPL-3.0. Optional, call-local reduced-cost bucket filtering.
 * Reference: original pricing/include/arc_elimination.hpp and its jump arcs.
 * This is a conservative finite-visit relaxation, NOT the original exact-label
 * concatenation algorithm. The shared physical bucket graph is never modified. */
#ifndef ROUTEOPT_DVRP_SAFE_ARC_FILTER_HPP
#define ROUTEOPT_DVRP_SAFE_ARC_FILTER_HPP
#include "pricing_internal.hpp"

namespace RouteOpt::Application::DVRP::PricingDetail {
    struct StartArcFilter {
        int startKey{}, customers{};
        std::size_t bucketCount{};
        // ((bin * customers + from - 1) * customers + to - 1).
        // Current/next retained bin, or -1 if no later bin retains this arc.
        std::vector<int> nextBins;
        double deletedMinimum{INF}; // Lower bound on EVERY route touching a deleted bucket arc.
        std::size_t removed{};
        std::optional<double> departure(int from,int to,double time,
                                        const BucketGraph& graph,bool jump) const;
    };
    struct SafeArcFilters {
        std::vector<StartArcFilter> starts;
        double dualObjective{}; // Downward-rounded current dual RHS objective, never an inherited LB.
        double minimumReducedCost{}; // delta=min(0, all-start relaxed minima), not an exact minimum.
        double roundingGuard{}, seconds{};
        std::size_t work{}, removed{};
        const StartArcFilter* find(int startKey) const;
    };
    // Caller supplies a checked route-cost UB (excluding fixedCostAfterTau) and
    // validated original Cost duals. Any soft budget, nonfinite computation or
    // optional allocation failure discards the WHOLE batch. Hard Interrupted
    // propagates, preserving the caller's single pricing deadline.
    std::optional<SafeArcFilters> buildSafeArcFilters(
        const PreparedStage&,const RmpDuals&,const RoundCosts&,const Budget&,
        PricingStatistics&,const BucketGraph&,double upperBound,std::size_t maxWork);
}
#endif
