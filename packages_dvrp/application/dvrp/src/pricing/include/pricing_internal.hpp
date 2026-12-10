/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP copy/adaptation sources (packages/application/cvrp/src/pricing/include):
 * label.hpp, pricing_functors.hpp, dominance.hpp, run_labeling.hpp,
 * set_resource_in_bucket_graph.hpp, get_topological_order.hpp,
 * write_columns_from_pricing.hpp. See each implementation for deviations. */
#ifndef ROUTEOPT_DVRP_PRICING_INTERNAL_HPP
#define ROUTEOPT_DVRP_PRICING_INTERNAL_HPP
#include "pricing_controller.hpp"
#include "route_opt_macro.hpp"
#include <chrono>
#include <limits>
#include <deque>
#include <stdexcept>

namespace RouteOpt::Application::DVRP::PricingDetail {
    struct StartArcFilter;
    using Clock = std::chrono::steady_clock;
    inline constexpr std::size_t NO_LABEL = std::numeric_limits<std::size_t>::max();
    inline constexpr double INF = std::numeric_limits<double>::infinity();
    struct Interrupted { PricingStatus status; const char* message; };
    struct HeuristicQuotaReached {};
    struct HeuristicBatchReady {};
    struct Budget {
        Clock::time_point began;
        const PricingOptions& options;
        mutable unsigned comparisonsUntilCheck{};
        // Absolute offsets from began. Direction scopes can reserve time without
        // renewing either the invocation soft limit or its hard deadline.
        double softDeadlineSeconds{INF};
        std::size_t softLabelLimit{NO_LABEL};
        std::size_t heuristicLabelLimit() const {
            return softLabelLimit==NO_LABEL?options.heuristicMaxLabels:softLabelLimit;
        }
        void check() const;
        void checkSearch() const;
        void checkDominance() const;
    };
    struct Timer {
        Clock::time_point began{Clock::now()};
        double& total;
        explicit Timer(double& seconds) : total(seconds) {}
        ~Timer() { total += std::chrono::duration<double>(Clock::now()-began).count(); }
    };
    struct PreparedStage {
        std::shared_ptr<const StageData> shared;
        const StageProblem& stage;
        const std::map<int,int>& index;
        const std::vector<std::vector<double>>& distances;
        BranchContext context;
        std::shared_ptr<const NgState> ng;
        std::shared_ptr<const CutState> cuts;
        explicit PreparedStage(const StageProblem& source,const BranchContext& branches = {})
            :PreparedStage(std::make_shared<const StageData>(source),branches) {}
        PreparedStage(std::shared_ptr<const StageData> source,const BranchContext& branches)
            :shared(std::move(source)),stage(shared ? shared->stage : throw std::invalid_argument("null stage data")),index(shared->index),distances(shared->distances),
             context(normalizeBranches(stage,branches)) {
            if(!shared->resourcesPrepared)throw std::invalid_argument("pricing requires prepared resources");
            if(stage.customers.size()>=MAX_NUM_CUSTOMERS)throw std::invalid_argument("customer bitset capacity exceeded");
        }
        int n() const { return shared->n(); }
    };
    // Round-local sufficient certificate for the existing ng length limit. For
    // shared backward labels use the whole group's max capacity/min start time.
    // Does not change the route domain or any extension/join/recovery guard.
    bool resourceCertifiesVisitLimit(const PreparedStage&,double maxCapacity,double earliestStart,const Budget&,bool relaxCapacity=false);
    // Numeric contributions belong to ONE pricing invocation, never to the graph cache.
    struct RoundCosts {
        std::vector<double> customers, rcc;
        int stride{};
        RoundCosts(const PreparedStage&,const RmpDuals&,const Budget&);
    };
    struct Label {
        int vertex{};
        std::size_t visits{};
        int pendingNext{-1}; // Unsatisfied undirected adjacency; -1 means none.
        double time{}, load{}, rc{}, cost{};
        routeOptLong visited;
        std::size_t predecessor{NO_LABEL};
        std::size_t lmState{NO_LABEL}; // Row in the workspace's flat, stable-index residue array.
        bool active{true}, extended{false};
    };
    struct Bucket {
        std::vector<std::size_t> labels, pending;
        std::size_t cursor{};
        double minimumRc{INF}, prefixMinimumRc{INF};
    };
    struct BucketTopology { std::vector<int> bucketArcs; };
    struct BucketGraph {
        int customers{};
        std::size_t adjacencyEntries{}, successorEntries{}, dependencyEntries{};
        std::vector<double> lower;
        std::vector<BucketTopology> buckets; // bin-major, customer index is 1-based.
        std::vector<std::vector<std::vector<int>>> order;
        std::vector<std::vector<int>> componentRank;
        std::size_t bin(double time) const;
        BucketTopology& at(int i, std::size_t b) { return buckets.at(b*customers+i-1); }
        const BucketTopology& at(int i, std::size_t b) const { return buckets.at(b*customers+i-1); }
    };
    struct SearchWorkspace {
        std::vector<Label> labels;
        std::vector<unsigned char> lmStates;
        std::vector<Bucket> buckets;
        std::vector<std::vector<std::size_t>> vertexLabels;
        std::deque<std::size_t> pending;
    };
    struct Work {
        const PreparedStage& data;
        const StartSpec& start;
        const RmpDuals& duals;
        const Budget& budget;
        PricingStatistics& stats;
        double weight{};
        double forwardLimit{INF}; // Bidirectional frontier; source is always retained.
        double capacityFrontier{INF}; // Keep one crossing label for return/join; do not extend it further.
        const StartArcFilter* safeFilter{}; // Current call/start only; never stored in the shared topology.
        const BucketGraph* filterGraph{};
        std::size_t otherRetainedLabels{}; // Backward records share this start's label quota.
        const std::vector<double>& sourceDistances;
        std::optional<RoundCosts> ownedCosts;
        const RoundCosts& costs;
        std::vector<double> branchContributions;
        bool hasRfMemory{};
        bool visitLimitCertified{}; // This actual forward start only; never used as the backward-group certificate.
        SearchWorkspace ownedWorkspace;
        SearchWorkspace& workspace;
        std::vector<Label>& labels;
        std::size_t bestLabel{NO_LABEL};
        double bestRc{INF}, bestCost{};
        struct FinishedLabel { std::size_t id; double cost, rc; };
        std::vector<FinishedLabel> negativeLabels;
        double negativeThreshold{RC_TOLERANCE};
        struct Crossing {std::size_t parent;int next;}; // Resources/cost are read from the prefix and immutable graph.
        std::vector<Crossing> frontier;
        std::size_t completedNegativeRoutes{}; // This start/call only; no exact-search stopping rule.
        std::vector<double> lmPenalties;
        std::vector<int> lmDenominators;
        struct LmVisit { std::size_t cut; int multiplier; };
        std::vector<std::vector<LmVisit>> lmVisits; // Existing node-memory sparse fast path.
        std::vector<std::vector<LmVisit>> lmArcVisits; // Arc cuts at C union memory-edge endpoints.
        std::vector<const Cuts::CutDefinition*> lmArcDefinitions; // Active-cut slots; null means Node.
        bool lmArcRetains(std::size_t cut,int from,int to) const;
        unsigned char residue(const Label& label,std::size_t cut) const;
        // Compiled per-start rules. RF external truth is constant (-1=true,-2=false).
        struct RfRule { int first, second; bool together; };
        std::vector<RfRule> rfRules;
        routeOptLong rfMask, bannedCustomers;
        std::vector<int> forcedNext, forcedPrevious; // -1=none, -2=conflict
        std::vector<std::pair<int,int>> forbiddenArcs;
        std::vector<std::vector<int>> requiredNeighbors; // Per-start undirected 1-side rules.
        bool rfAllowed(const routeOptLong& visited, bool finishing) const;
        bool arcAllowed(int from, int to) const;
        Work(const PreparedStage&, const StartSpec&, const RmpDuals&, const Budget&, PricingStatistics&,
             SearchWorkspace* memory=nullptr,const RoundCosts* preparedCosts=nullptr,bool seedSource=true);
        Bucket& bucket(int i,std::size_t b) {return workspace.buckets.at(b*data.n()+i-1);}
        double arc(int from, int to) const;
        double branchDual(int from,int to) const;
        double cutDual(int from,int to) const;
        double customerDual(int j) const {
            const auto found=duals.capacityDuals.find(start.startKey);
            return costs.customers[j]+(found==duals.capacityDuals.end()?0.:found->second*data.stage.customers[j-1].demand);
        }
        std::optional<double> filteredDeparture(int from,int to,double time);
        std::optional<Label> extend(std::size_t parent, int customer);
        bool dominates(const Label& a, const Label& b);
        std::size_t retain(Label label);
        std::optional<std::size_t> insert(std::vector<std::size_t>& atVertex, Label label);
        void complete(std::size_t id);
        PricedRoute recover(std::size_t id,double cost,double rc) const;
        PricedRoute validateSequence(StageRoute route,double cost,double rc) const;
        std::vector<PricedRoute> candidates(const StartPricingResult&) const;
        StartPricingResult result() const;
    };
    BucketGraph buildBucketGraph(Work& work,bool backward=false,std::size_t usedNodes=0,std::size_t usedArcs=0);
    void runPlain(Work& work);
    void runBucket(Work& work,const BucketGraph& graph);
}
#endif
