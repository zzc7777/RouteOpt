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
#include <cassert>
#include <chrono>
#include <cstdint>
#include <limits>
#include <deque>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace RouteOpt::Application::DVRP::PricingDetail {
    // Test replay restores traversal geometry only, never labels or prices.
    struct ReplayAccess {
        static void restoreSlots(DVRP_PricingController&,std::map<int,std::size_t> slots);
    };
    struct StartArcFilter;
    using Clock = std::chrono::steady_clock;
    inline constexpr std::size_t NO_LABEL = std::numeric_limits<std::size_t>::max();
    inline constexpr double INF = std::numeric_limits<double>::infinity();
    struct Interrupted { PricingStatus status; const char* message; std::optional<int> cutStart{}; };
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
        double cutBinDeadline{INF};
        // Poll like the aligned labeler without enabling its half-price
        // or service-start conventions in the enumeration workspace.
        bool completionPolling{};
        std::optional<int> cutBinStart;
        void beginCutDirection(double now,double used,int key=0) {
            if(options.cutDirectionSeconds)cutBinDeadline=now+(*options.cutDirectionSeconds-used);
            else if(const auto limit=options.startDirectionLimit(key)) {
                // The clock for this start (or a compatible suffix group) excludes
                // all other groups' work. The hard budget still starts at began.
                cutBinDeadline=now+*limit;
                cutBinStart=key;
            }
        }
        void finishBin() const {
            // Like RouteOpt runLabeling, only the labeling pass is charged to the trial.
            if(cutBinDeadline!=INF && std::chrono::duration<double>(Clock::now()-began).count()>=cutBinDeadline) {
                if(cutBinStart)check(); // Never attribute a hard deadline to an individual start.
                throw Interrupted{PricingStatus::TimeLimit,"cut repricing direction limit",cutBinStart};
            }
        }
        std::size_t heuristicLabelLimit() const {
            return softLabelLimit==NO_LABEL?options.heuristicMaxLabels:softLabelLimit;
        }
        void check() const;
        double dominanceLimit(double rc) const {
            // dominance.hpp: tmp_ki_rc_sub, with RC_TOLERANCE < 0.
            // Heuristic ties may favor the existing label; pricing proofs may not.
            return options.routeoptSupply && options.level!=PricingLevel::Exact ? rc-RC_TOLERANCE : rc;
        }
        void checkSearch() const;
        // RouteOpt polls by bin. A large SCC or join can outlive the entire
        // remaining budget, so bound the interval inside a bin as well.
        void checkDominance() const {
            if(!comparisonsUntilCheck) {
                checkSearch();
                comparisonsUntilCheck=(options.routeoptSupply || completionPolling)?2048u:64u;
            }
            --comparisonsUntilCheck;
        }
        void checkHotLoop() const {
            if(options.routeoptSupply || completionPolling)checkDominance();
            else checkSearch();
        }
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
    // bitmap per compatible group in a pricing round. Only customers can seed or carry a residue.
    struct LmPlan {
        using Slot=std::uint32_t;
        static constexpr Slot absent=std::numeric_limits<Slot>::max();
        struct Rule { std::size_t definition; double penalty; int denominator; bool arc; };
        struct Vertex {
            std::vector<Slot> local, global, seeds; // Global -> local; local -> global; local seeds.
            std::vector<double> penalties;          // Same compact index as label residues.
            std::vector<unsigned char> initial; // C union memory, local indices only.
        };
        std::vector<Rule> rules;
        std::vector<Vertex> vertices;
        std::vector<std::size_t> edgeRows;
        std::vector<std::uint64_t> edgeBits;
        LmPlan(const PreparedStage&,const RmpDuals&,const Budget&,int startKey);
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
        std::vector<double> arcPrices; // Non-source arcs, one LP/dual only.
        int stride{};
        LmPlan rank1; // Shared plan or the origin's plan.
        std::vector<LmPlan> otherPlans;
        std::map<int,std::size_t> planIndex; // Index 0 is rank1; absent map = all shared.
        const LmPlan& planFor(int key) const {
            const auto i=planIndex.empty()?0:planIndex.at(key);
            return i?otherPlans.at(i-1):rank1;
        }
        RoundCosts(const PreparedStage&,const RmpDuals&,const Budget&);
    };
    struct Label {
        int vertex{};
        // Physical suffix ID within one backward pricing call. Not a dominance resource.
        std::uint32_t physicalSuffix{};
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
    enum class BucketAxis { Completion, ServiceStart, Capacity };
    // 0 and 1 are serialized in capture format v5. CapturedV3 is
    // reconstructed only for historical SCC verification.
    enum class BucketOrder { Current=0, RetainedArcs=1, CapturedV3=2 };
    struct BucketGraph {
        int customers{};
        BucketAxis axis{BucketAxis::Completion};
        BucketOrder topology{BucketOrder::Current};
        double capacity{}, roundingGuard{};
        std::vector<double> service;
        std::size_t adjacencyEntries{}, successorEntries{}, dependencyEntries{};
        std::vector<double> lower;
        std::vector<BucketTopology> buckets; // bin-major, customer index is 1-based.
        std::vector<std::vector<std::vector<int>>> order;
        std::vector<std::vector<int>> componentRank;
        std::size_t bin(double resource) const;
        std::size_t timeBin(int j,double time) const {
            if(axis==BucketAxis::ServiceStart)time-=service[j];
            return bin(time>0.?time:0.);
        }
        // RouteOpt CAP_MAIN_RESOURCE accounts demand on departure in the
        // forward direction and arrival in reverse. Read the predecessor's
        // actual load instead of subtracting demand at a bin boundary.
        std::size_t forwardBin(const Label& l,const std::vector<Label>& labels) const {
            if(axis==BucketAxis::Capacity)return bin(labels[l.predecessor].load);
            // Subtracting service can round below the departure of a
            // colocated zero-travel predecessor, e.g. (1.6+3)-3 < 1.6.
            // The predecessor's completion bounds this service start from
            // below. Only the bin index is clamped, never the actual resource.
            if(axis==BucketAxis::ServiceStart)
                return bin(std::max(labels[l.predecessor].time,l.time-service[l.vertex]));
            return timeBin(l.vertex,l.time);
        }
        std::size_t backwardBin(const Label& l) const {
            if(axis!=BucketAxis::Capacity)return timeBin(l.vertex,l.time);
            return bin(capacity>l.load?capacity-l.load:0.);
        }
        std::size_t firstJoinBin(int j,double earliest,double load) const {
            if(axis!=BucketAxis::Capacity)return timeBin(j,earliest);
            // Each actual R <= capacity. Rounding may not remove an equality.
            return bin(load>roundingGuard?load-roundingGuard:0.);
        }
        BucketTopology& at(int i, std::size_t b) { return buckets.at(b*customers+i-1); }
        const BucketTopology& at(int i, std::size_t b) const { return buckets.at(b*customers+i-1); }
    };
    struct SearchWorkspace {
        std::vector<Label> labels;
        std::vector<unsigned char> lmStates;
        std::vector<LmPlan::Slot> lmActive; // Active indices are local to this label's vertex.
        std::vector<std::size_t> displaced; // Scratch for one open-bucket insertion, not a pending queue.
        void clearLabels() { labels.clear();lmStates.clear();lmActive.clear();displaced.clear(); }
        std::vector<Bucket> buckets;
        std::vector<std::vector<std::size_t>> vertexLabels;
        std::deque<std::size_t> pending;
    };
    // pricing_functors.hpp::sortLabelsInBinByRC uses stable list::sort.
    // The open vector stores the current list head at the *back*, including
    // moves to the front, so equal prices cannot be resolved by label ID.
    inline void sealAlignedBin(std::vector<std::size_t>& ids,const std::vector<Label>& labels,
                               const Budget& budget) {
        if(ids.size()<2)return;
        std::reverse(ids.begin(),ids.end());
        std::stable_sort(ids.begin(),ids.end(),[&](auto a,auto b) {
            budget.checkDominance();
            return labels[a].rc<labels[b].rc;
        });
    }

    // RouteOpt dominance.hpp::doDominance. The back of the ID vector is
    // the open list's front. Neither the expansion queue nor a closed (RC-
    // sorted) bucket participates in move-to-front.
    template<class Search>
    std::optional<std::size_t> insertUndominated(Search& search,SearchWorkspace& pool,const Budget& budget,
                                                std::vector<std::size_t>& ids,Label&& next) {
        auto& displaced=pool.displaced;
        displaced.clear();
        const auto limit=budget.dominanceLimit(next.rc);
        bool replacing=false;
        for(std::size_t i=ids.size();i>0;) {
            const auto id=ids[--i];
            const auto& old=pool.labels[id];
            if(!old.active){displaced.push_back(id);continue;}
            // All cut supplements are nonnegative. Preserve the exact RC
            // comparisons of both DVRP predicates, and prefer old on a tie.
            if(!replacing && old.rc<=limit && search.dominanceCore(old,next)) {
                if(i+1<ids.size()) {
                    std::move(ids.begin()+i+1,ids.end(),ids.begin()+i);
                    ids.back()=id;
                }
                return {};
            }
            // RouteOpt doDominance enters a one-way removal scan after
            // the first replacement. Still require full dominance for every
            // removal and defer all mutations until retain() succeeds.
            if(next.rc<=budget.dominanceLimit(old.rc)) {
                if(search.dominanceCore(next,old)) {
                    displaced.push_back(id);
                    replacing=budget.options.routeoptSupply;
                }
            } else if(replacing)budget.checkDominance();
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
    // Borrowed for a single extension. The predicate sees only the old
    // label and the proposed endpoint, never a label with unfinished cost.
    struct CompletionGate {
        virtual bool accepts(bool forward,const SearchWorkspace& pool,const Label& parent,
                             int customer,double completion) const=0;
    protected:
        ~CompletionGate()=default;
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
        bool deferExtendedReturns{}; // Initial heuristic supply only, never part of an exact proof.
        // Capacity-first propagation charges i on i->j. An over-half prefix
        // still returns at i; only its feasible outgoing arcs cross the split.
        bool collectCapacityCrossings() const {
            return budget.options.routeoptSupply && budget.options.frontierJoins &&
                !budget.options.safeArcs.enabled && capacityFrontier!=INF;
        }
        const StartArcFilter* safeFilter{}; // Current call/start only; never stored in the shared topology.
        const BucketGraph* filterGraph{};
        std::size_t otherRetainedLabels{}; // Backward records share this start's label quota.
        const std::vector<double>& sourceDistances;
        std::optional<RoundCosts> ownedCosts;
        const RoundCosts& costs;
        const LmPlan& lm; // Compiled once per active rule set; no lookups in extension or joins.
        double halfCapacityDual{};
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
        // Like concatenate_labels_in_forward_cg, local to this actual start.
        // Store stable prefix IDs, not movable vector elements or raw pointers.
        struct TimedCrossing {std::size_t parent;double earliest;}; // Completion at j, including waiting and service.
        std::unordered_map<std::pair<int,int>,std::vector<TimedCrossing>,PairHasher> crossingsByArc;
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
        double arcPrice(int from,int to,double length) const {
            // Customer prices are paid half on each side, as in
            // pricePartitioning. Never share a source leg or vehicle dual.
            const auto index=std::size_t(from)*costs.stride+to;
            double value=from?costs.arcPrices[index]:
                weight*length-(to<=data.n()?.5*costs.customers[to]:0.);
            if(!branchContributions.empty())value-=branchContributions[index];
            if(halfCapacityDual) {
                if(from)value-=halfCapacityDual*data.stage.customers[from-1].demand;
                if(to<=data.n())value-=halfCapacityDual*data.stage.customers[to-1].demand;
            }
            return value;
        }
        double customerDual(int j) const {
            const auto found=duals.capacityDuals.find(start.startKey);
            return costs.customers[j]+(found==duals.capacityDuals.end()?0.:found->second*data.stage.customers[j-1].demand);
        }
        std::optional<double> filteredDeparture(int from,int to,double time);
        std::optional<Label> extend(std::size_t parent, int customer,const CompletionGate* gate=nullptr);
        bool dominates(const Label& a, const Label& b);
        // Bucket callers only: the endpoint and reduced-cost direction are known.
        bool dominanceCore(const Label& a,const Label& b);
        std::size_t retain(Label label);
        std::optional<std::size_t> insert(std::vector<std::size_t>& atVertex, Label label);
        void complete(std::size_t id);
        PricedRoute recover(std::size_t id,double cost,double rc) const;
        PricedRoute validateSequence(StageRoute route,double cost,double rc) const;
        std::vector<PricedRoute> candidates(const StartPricingResult&) const;
        StartPricingResult result() const;
    };
    BucketGraph buildBucketGraph(Work& work,bool backward=false,std::size_t usedNodes=0,std::size_t usedArcs=0,
                                 BucketAxis axis=BucketAxis::Completion,BucketOrder order=BucketOrder::Current);
    void runPlain(Work& work);
    void runBucket(Work& work,const BucketGraph& graph);
}
#endif
