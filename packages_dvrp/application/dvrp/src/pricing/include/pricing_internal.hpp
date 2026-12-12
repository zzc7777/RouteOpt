/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP copy/adaptation sources (packages/application/cvrp/src/pricing/include):
 * label.hpp, pricing_functors.hpp, dominance.hpp, run_labeling.hpp,
 * set_resource_in_bucket_graph.hpp, get_topological_order.hpp,
 * write_columns_from_pricing.hpp. See each implementation for deviations. */
#ifndef ROUTEOPT_DVRP_PRICING_INTERNAL_HPP
#define ROUTEOPT_DVRP_PRICING_INTERNAL_HPP
#include "pricing_controller.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <deque>
#include <stdexcept>
#include <utility>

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
    struct Label;
    struct SearchWorkspace;
    // RouteOpt rank1_cuts/chg_rc_getter: one immutable slot order and edge
    // bitmap per pricing round. Only customers can seed or carry a residue.
    struct LmPlan {
        using Slot=std::uint32_t;
        static constexpr Slot absent=std::numeric_limits<Slot>::max();
        struct Rule { std::size_t definition; double penalty; int denominator; bool arc; };
        struct Vertex {
            std::vector<Slot> local, seeds; // Global slot -> compact index; slots with positive multipliers.
            std::vector<unsigned char> initial; // C union memory, local indices only.
        };
        std::vector<Rule> rules;
        std::vector<Vertex> vertices;
        std::vector<std::size_t> edgeRows;
        std::vector<std::uint64_t> edgeBits;
        LmPlan(const PreparedStage&,const RmpDuals&,const Budget&);
        bool retains(std::size_t cut,int from,int to) const {
            if(!rules[cut].arc)return true; // Node retention checked by endpoint membership.
            const auto row=edgeRows[std::size_t(from)*vertices.size()+to];
            return (edgeBits[row+cut/64]>>(cut%64))&1;
        }
        unsigned char residue(const SearchWorkspace&,const Label&,std::size_t cut) const;
        void extend(SearchWorkspace&,const Label& previous,Label& next) const;
        bool dominates(const SearchWorkspace&,const Label& a,const Label& b) const;
        bool concatenate(double& rc,double cutoff,const SearchWorkspace&,const Label&,
                         const SearchWorkspace&,const Label&) const;
    };
    // Numeric contributions belong to ONE pricing invocation, never to the graph cache.
    struct RoundCosts {
        std::vector<double> customers, rcc;
        int stride{};
        LmPlan rank1;
        RoundCosts(const PreparedStage&,const RmpDuals&,const Budget&);
    };
    struct Label {
        int vertex{};
        std::size_t visits{};
        int pendingNext{-1}; // Unsatisfied undirected adjacency; -1 means none.
        double time{}, load{}, rc{}, cost{};
        routeOptLong visited;
        std::size_t predecessor{NO_LABEL};
        std::size_t lmState{},lmBegin{}; // Offsets in lmStates and lmActive; no pointers across reallocation.
        LmPlan::Slot lmCount{};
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
        std::vector<LmPlan::Slot> lmActive;
        std::vector<std::size_t> displaced; // Scratch for one open-bucket insertion, not a pending queue.
        void clearLabels() { labels.clear();lmStates.clear();lmActive.clear();displaced.clear(); }
        std::vector<Bucket> buckets;
        std::vector<std::vector<std::size_t>> vertexLabels;
        std::deque<std::size_t> pending;
    };
    // RouteOpt dominance.hpp::doDominance. The back of the ID vector is
    // the open list's front. Neither the expansion queue nor a closed (RC-
    // sorted) bucket participates in move-to-front.
    template<class Search>
    std::optional<std::size_t> insertUndominated(Search& search,SearchWorkspace& pool,
                                                std::vector<std::size_t>& ids,Label&& next) {
        auto& displaced=pool.displaced;
        displaced.clear();
        for(std::size_t i=ids.size();i>0;) {
            const auto id=ids[--i];
            const auto& old=pool.labels[id];
            if(!old.active){displaced.push_back(id);continue;}
            // All cut supplements are nonnegative. Preserve the exact RC
            // comparisons of both DVRP predicates, and prefer old on a tie.
            if(old.rc<=next.rc && search.dominates(old,next)) {
                if(i+1<ids.size()) {
                    std::move(ids.begin()+i+1,ids.end(),ids.begin()+i);
                    ids.back()=id;
                }
                return {};
            }
            if(next.rc<=old.rc && search.dominates(next,old))displaced.push_back(id);
        }
        // A later rejection or a soft limit in dominates/retain must not
        // invalidate old labels. Keep their stable IDs for predecessor chains.
        const auto id=search.retain(std::move(next));
        if(!displaced.empty()) {
            for(auto old:displaced)pool.labels[old].active=false;
            ids.erase(std::remove_if(ids.begin(),ids.end(),[&](auto old){return !pool.labels[old].active;}),ids.end());
        }
        ids.push_back(id);
        return id;
    }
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
