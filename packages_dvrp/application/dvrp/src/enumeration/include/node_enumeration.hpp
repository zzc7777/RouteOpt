/* RouteOpt GPL-3.0. Complete improving-domain elementary route enumeration.
 * Adapted from pricing/include/enumeration.hpp: same-node-set dominance,
 * resource-bounded half paths and gap-bounded concatenation. */
#ifndef ROUTEOPT_DVRP_NODE_ENUMERATION_HPP
#define ROUTEOPT_DVRP_NODE_ENUMERATION_HPP
#include "root_cg_controller.hpp"

namespace RouteOpt::Application::DVRP {
enum class EnumerationStatus { Complete, TimeLimit, ResourceLimit, Error, NotApplicable };
struct EnumerationOptions {
    bool enabled{false};
    double timeLimitSeconds{2.0};
    std::size_t maxLabels{1000000}, maxRoutes{100000};
    double maxRelativeGap{0.05};
    bool ngCompletion{false}; // Build start-specific completion tables before elementary enumeration.
};
struct EnumerationResult {
    EnumerationStatus status{EnumerationStatus::NotApplicable};
    // Cheapest real-cost representative per (start, customer set, branch rows).
    // Empty on any incomplete/interrupted search, never an implicit certificate.
    std::vector<RmpColumn> columns;
    double seconds{}, upperBound{}, certifiedLowerBound{}, reducedCostThreshold{};
    std::size_t generatedLabels{}, dominanceChecks{}, boundPrunes{}, startsCompleted{};
    std::size_t joinChecks{}, candidateRoutes{}, fixedArcs{};
    std::size_t completionLabels{}, completionChecks{}, completionPrunes{};
    std::size_t reusedLabels{}; // Included in completionLabels and its quota.
    const char* enumerationStep{"start"};
    std::size_t stageId{}, modelRevision{};
    OptimizationStamp stamp;
    BranchContext context;
    std::string message;
};
EnumerationResult enumerateImprovingRoutes(std::shared_ptr<const StageData>,
    const RootCgResult&, double verifiedUpperBound, const EnumerationOptions&,
    double remainingSeconds,DVRP_PricingController* price=nullptr,const IntegerWitness* witness=nullptr);
}
#endif
