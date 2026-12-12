/* RouteOpt GPL-3.0. DVRP adaptation of reverse resource labeling and bucket/SCC
 * scheduling. See design 15/15a for completion-time and multi-start conventions. */
#ifndef ROUTEOPT_DVRP_BIDIRECTIONAL_INTERNAL_HPP
#define ROUTEOPT_DVRP_BIDIRECTIONAL_INTERNAL_HPP
#include "pricing_internal.hpp"

namespace RouteOpt::Application::DVRP::PricingDetail {
    struct BidirectionalWorkspace {
        SearchWorkspace backward;
        std::optional<BucketGraph> graph;
        std::size_t bucketCount{};
        double balancedFraction{0.5}, configuredFraction{0.5};
        BidirectionalSplitResource configuredSplitResource{BidirectionalSplitResource::Time};
        bool hasBalance{}, alignedBalance{};
        double adjustment{.2};
        int lastDirection{};
        std::size_t liveForward{}, liveBackward{};
        void adjustMeeting(double fraction,bool reuse);
    };
    // Same compiled suffix rules/costs for all members of this search group.
    // The source-specific Work is only a provider of those immutable rules.
    struct BackwardSearch {
        const Work& w;
        SearchWorkspace& memory;
        std::vector<Label>& labels;
        double capacity{}, meeting{};
        bool visitLimitCertified{}; // Certified against all compatible starts, before any capacity-frontier split.
        BackwardSearch(const Work&,SearchWorkspace&,double capacity,double meeting,bool visitLimitCertified=false);
        std::optional<Label> extend(std::size_t child,int customer);
        bool dominates(const Label&,const Label&);
        std::size_t retain(Label);
        std::optional<std::size_t> insert(std::vector<std::size_t>&,Label);
        void run(const BucketGraph* graph);
    };
    void runBidirectional(const PreparedStage&,const RmpDuals&,const RoundCosts&,
        const Budget&,PricingResult&,SearchWorkspace&,BidirectionalWorkspace&,
        const BucketGraph* forwardGraph,const BucketGraph* backwardGraph,double meeting,double fraction,
        const struct SafeArcFilters* filters=nullptr);
}
#endif
