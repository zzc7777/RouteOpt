/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP bounded adaptation of branching/common/initial_screen.hpp,
 * candidate_selector and bkf. Score observations are NEVER bound certificates. */
#ifndef ROUTEOPT_DVRP_BRANCH_TESTING_HPP
#define ROUTEOPT_DVRP_BRANCH_TESTING_HPP
#include "branching.hpp"
#include <array>
#include <map>
#include <span>

namespace RouteOpt::Application::DVRP {
    enum class ProbeLevel { Lp, Heuristic, Exact };
    struct BranchTestingOptions {
        bool enabled{false},useHistory{true},useBkf{true};
        std::size_t lpCandidates{30},heuristicCandidates{3},exactCandidates{2};
        double nodeSeconds{2},stageSeconds{10},lpSeconds{.1},heuristicSeconds{.25},exactSeconds{.5};
        std::size_t maxHeuristicIterations{20},maxExactIterations{100},maxLabels{20000};
        // Optional RouteOpt BKF N. Zero retains the original DVRP policy.
        std::size_t lpPopulation{},heuristicPopulation{};
    };
    void validateBranchTestingOptions(const BranchTestingOptions&);
    struct BranchProbeSample {
        ProbeLevel level{ProbeLevel::Lp};
        BranchCandidate candidate;
        bool side{}; // false = 0 branch, true = 1 branch.
        std::optional<double> objective; // Caller supplies comparable real-route Cost LP ONLY.
        double seconds{};
        bool completed{}; // No timeout/artificial/heuristic stopping claim becomes a proof.
        std::string message;
    };
    struct BranchKChoice {
        std::size_t count{};
        double alpha{};
        bool adapted{};
    };
    struct BranchTestingStatistics {
        std::size_t historyHits{},samples{},bkfCalls{},bkfAdaptations{},nodeObservations{};
        std::array<std::size_t,3> lastK{},testingPairs{};
        std::array<double,3> testingSeconds{};
        double nodeSeconds{},rBest{},f{};
        std::size_t timedNodes{};
        std::array<double,2> sideTime{},nodeTime{}; // BKF LP and heuristic means.
    };
    class BranchTestingState {
    public:
        // One instance per BP solve: no history, cut state, or timing crosses stages.
        BranchTestingState(std::size_t stageId,BranchStrategy strategy);
        std::vector<BranchCandidate> screen(std::span<const BranchCandidate>,std::size_t cap,bool useHistory);
        bool record(const BranchProbeSample&,double parentObjective);
        // Rank and learn one complete-pair layer. Raw trial objectives are never edited.
        std::vector<BranchCandidate> rankRouteOpt(std::span<const BranchCandidate>,
            std::span<const BranchProbeSample>,double parentObjective);
        // Samples must belong to one testing level. Complete two-sided scores lead;
        // unscored candidates keep their input order and are never given fake lifts.
        std::vector<BranchCandidate> rank(std::span<const BranchCandidate>,
            std::span<const BranchProbeSample>,double parentObjective,std::size_t cap) const;
        BranchKChoice bestK(ProbeLevel,std::size_t available,std::size_t cap,
            std::optional<double> upperBound,double lowerBound,std::size_t population=0);
        void observeNode(double lift,std::size_t depth,bool side,std::size_t selectedK,
            double alpha,double nodeSeconds);
        void observeTesting(ProbeLevel,double seconds,std::size_t pairs);
        void observeRouteOptTimes(double cgSeconds,const std::array<double,3>& seconds,
                                  const std::array<std::size_t,3>& sides);
        void observeF(double gap);
        const BranchTestingStatistics& statistics() const {return statistics_;}
        std::size_t stageId() const {return stageId_;}
        BranchStrategy strategy() const {return strategy_;}
    private:
        struct Mean {long double sum{};std::size_t count{};};
        struct GeometricMean {long double logSum{};std::size_t count{};};
        using Sides=std::array<Mean,2>;
        std::size_t stageId_{};
        BranchStrategy strategy_{};
        std::map<BranchDecision,std::array<Sides,3>> history_;
        std::map<std::size_t,std::array<GeometricMean,2>> depths_;
        std::array<bool,3> initialized_{};
        BranchTestingStatistics statistics_;
        BranchDecision key(const BranchCandidate&) const;
        std::optional<long double> historyScore(const BranchCandidate&) const;
    };
}
#endif
