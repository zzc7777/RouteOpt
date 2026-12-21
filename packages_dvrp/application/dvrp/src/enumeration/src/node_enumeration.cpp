/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of enumeration.hpp: elementary half-route enumeration,
 * SAME complete node-set dominance and improving-domain concatenation.
 * Existing Work/BackwardSearch retain resource and lm-SRC propagation.
 * Unlike ordinary pricing, no visited-SUBSET dominance or candidate cap.
 * Bounds relax resources and nonnegative lm costs, never the real routes. */
#include "node_enumeration.hpp"
#include "bidirectional_internal.hpp"
#include "cut_controller.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <unordered_map>

namespace RouteOpt::Application::DVRP {
namespace {
using namespace PricingDetail;
using Signature=std::vector<unsigned char>;
using SetLabels=std::unordered_map<routeOptLong,std::vector<std::size_t>>;
void require(bool yes,const char* message) {if(!yes)throw std::invalid_argument(message);}
double finite(double x) {if(!std::isfinite(x))throw std::runtime_error("enumeration nonfinite arithmetic");return x;}
double down(double x) {return std::nextafter(finite(x),-INF);}
struct RouteLimit {};
struct BranchSignature {
    const Work& w;
    std::map<DirectedArc,std::size_t> rows;
    explicit BranchSignature(const Work& work):w(work) {
        for(const auto& [arc,value]:w.duals.branches)rows.emplace(arc,rows.size());
    }
    Signature empty() const {return Signature(rows.size(),0);}
    Signature extend(Signature s,int from,int to) const {
        if(rows.empty())return s; // RF/no-ng has no explicit arc-row signature.
        auto ep=[&](int i){return i==0?ArcEndpoint{ArcEndpointKind::Source,0}:
            i==w.data.n()+1?ArcEndpoint{ArcEndpointKind::Return,0}:
            ArcEndpoint{ArcEndpointKind::Customer,w.data.stage.customers[i-1].id};};
        if(auto it=rows.find(projectArc(w.start.startKey,ep(from),ep(to),w.data.context.strategy));it!=rows.end()) {
            require(s[it->second]<255,"enumeration branch signature overflow");++s[it->second];
        }
        return s;
    }
};
// Up-to-n-customer walks are a relaxation of every elementary completion.
// Keep direction, RCC and branch prices; dropping nonnegative lm carries is safe.
// nextafter rounds every DP sum down. The caller additionally preserves the
// CG numerical guard (this is the same floating protocol, not rational proof).
struct CompletionBounds {
    Work& w;
    std::vector<std::vector<double>> suffix, prefix, toHead;
    std::vector<std::vector<bool>> allowed;
    CompletionBounds(Work& work,double threshold,EnumerationResult& output):w(work) {
        const int n=w.data.n(),sink=n+1;
        suffix.assign(n+1,std::vector<double>(n+1,INF));
        prefix.assign(n+1,std::vector<double>(n+1,INF));
        toHead.assign(n+1,std::vector<double>(n+1,INF));
        allowed.assign(n+1,std::vector<bool>(n+2,true));
        auto edge=[&](int i,int j){return down(down(w.arc(i,j)-w.branchDual(i,j))-w.cutDual(i,j));};
        for(int i=0;i<=n;++i)if(w.arcAllowed(i,sink))suffix[0][i]=edge(i,sink);
        prefix[0][0]=w.labels[0].rc;
        for(int visits=0;visits<=n;++visits) {
            w.budget.check();
            if(visits) {
                prefix[visits]=prefix[visits-1];suffix[visits]=suffix[visits-1];
                for(int i=0;i<=n;++i)for(int j=1;j<=n;++j)if(i!=j&&w.arcAllowed(i,j)) {
                    w.budget.checkDominance();
                    const double step=down(edge(i,j)-w.customerDual(j));
                    if(std::isfinite(prefix[visits-1][i]))
                        prefix[visits][j]=std::min(prefix[visits][j],down(prefix[visits-1][i]+step));
                    if(std::isfinite(suffix[visits-1][j]))
                        suffix[visits][i]=std::min(suffix[visits][i],down(step+suffix[visits-1][j]));
                }
            }
            for(int j=1;j<=n;++j)for(int i=0;i<=n;++i)
                if(i!=j&&w.arcAllowed(i,j)&&std::isfinite(prefix[visits][i]))
                    toHead[visits][j]=std::min(toHead[visits][j],down(prefix[visits][i]+edge(i,j)));
        }
        // Route-level RC fixing: if even this walk relaxation cannot fit an arc
        // into the improving domain, no feasible elementary route can use it.
        for(int i=0;i<=n;++i)for(int j=1;j<=sink;++j) {
            w.budget.check();double best=INF;
            if(i!=j&&w.arcAllowed(i,j)) {
                if(j==sink) {
                    for(int used=0;used<=n;++used)if(std::isfinite(prefix[used][i]))
                        best=std::min(best,down(prefix[used][i]+edge(i,j)));
                } else {
                    for(int used=0;used<n;++used)
                        if(std::isfinite(prefix[used][i])&&std::isfinite(suffix[n-used-1][j]))
                            best=std::min(best,down(down(prefix[used][i]+down(edge(i,j)-w.customerDual(j)))+suffix[n-used-1][j]));
                }
            }
            if(best>threshold){allowed[i][j]=false;++output.fixedArcs;}
        }
    }
};
struct Collector {
    Work& w;
    BackwardSearch& backward;
    EnumerationResult& out;
    const EnumerationOptions& options;
    double threshold;
    using Key=std::tuple<int,std::vector<int>,std::vector<int>>;
    std::map<Key,std::size_t> representatives;
    // The exact search has full visit memory. Keep first-discovery order,
    // and separate any different branch coefficients even for equal sets.
    // IDs are start-local; neither arena lends pointers to the collector.
    const BranchSignature& signatures;
    const std::vector<Signature>& frontSignatures;
    const std::vector<Signature>& backSignatures;
    bool useTags;
    struct Tag {std::size_t front,tail;double cost,rc,ordered;};
    std::vector<Tag> winners;
    std::unordered_map<routeOptLong,std::map<Signature,std::size_t>> tags;
    StageRoute recover(std::size_t forward,std::size_t back) const {
        StageRoute route;route.startKey=w.start.startKey;
        for(auto id=forward;w.labels.at(id).vertex!=0;id=w.labels[id].predecessor)
            route.customerSequence.push_back(w.data.stage.customers[w.labels[id].vertex-1].id);
        std::reverse(route.customerSequence.begin(),route.customerSequence.end());
        if(back!=NO_LABEL)for(auto id=back;backward.labels.at(id).vertex!=w.data.n()+1;id=backward.labels[id].predecessor)
            route.customerSequence.push_back(w.data.stage.customers[backward.labels[id].vertex-1].id);
        return route;
    }
    void collect(std::size_t forward,std::size_t back,double cost,double rc) {
        const auto& front=w.labels.at(forward);
        const auto sink=w.data.n()+1;
        if(!w.data.context.decisions.empty() && !routeAllowed(recover(forward,back),w.data.context))return;
        ++out.candidateRoutes;
        auto members=front.visited;
        auto key=signatures.extend(frontSignatures.at(forward),front.vertex,
                                   back==NO_LABEL?sink:backward.labels.at(back).vertex);
        // Sum in driving order like validateSequence, including the return.
        double ordered=front.cost;
        int previous=front.vertex;
        if(back!=NO_LABEL) {
            members|=backward.labels.at(back).visited;
            const auto& other=backSignatures.at(back);
            for(std::size_t i=0;i<key.size();++i) {
                require(key[i]+other[i]<=255,"enumeration branch signature overflow");
                key[i]+=other[i];
            }
            for(auto id=back;backward.labels[id].vertex!=sink;id=backward.labels[id].predecessor) {
                int j=backward.labels[id].vertex;
                ordered=finite(ordered+w.arc(previous,j));previous=j;
            }
        }
        ordered=finite(ordered+w.arc(previous,sink));
        auto [it,added]=tags[members].emplace(std::move(key),winners.size());
        if(added) {
            if(out.columns.size()+winners.size()>=options.maxRoutes)throw RouteLimit{};
            winners.push_back({forward,back,cost,rc,ordered});
        } else {
            auto& old=winners.at(it->second);
            if(ordered<old.ordered || (ordered==old.ordered &&
                 recover(forward,back).customerSequence<recover(old.front,old.tail).customerSequence))
                old={forward,back,cost,rc,ordered};
        }
    }
    void emit() {
        for(const auto& tag:winners) {
            w.budget.check();
            auto route=recover(tag.front,tag.tail);
            require(routeAllowed(route,w.data.context),"enumeration tag violates branch");
            auto checked=w.validateSequence(std::move(route),tag.cost,tag.rc);
            require(checked.cost==tag.ordered,"ordered tag cost changed on recovery");
            auto set=checked.route.customerSequence;std::sort(set.begin(),set.end());
            require(std::adjacent_find(set.begin(),set.end())==set.end(),"enumeration repeated customer");
            out.columns.push_back({out.columns.size(),std::move(checked.route),checked.cost,-1});
        }
    }
    void add(std::size_t forward,std::size_t back,double cost,double rc) {
        w.budget.check();if(rc>threshold)return;
        if(useTags) {collect(forward,back,cost,rc);return;}
        StageRoute route=recover(forward,back);
        if(!routeAllowed(route,w.data.context))return;
        auto checked=w.validateSequence(std::move(route),cost,rc);
        std::vector<int> set=checked.route.customerSequence;std::sort(set.begin(),set.end());
        require(std::adjacent_find(set.begin(),set.end())==set.end(),"enumeration repeated customer");
        std::vector<int> coefficients(w.duals.branches.size());
        if(!w.duals.branches.empty()) {
            const auto arcs=routeBranchArcs(checked.route,w.data.context.strategy);
            std::size_t at=0;
            for(const auto& [a,y]:w.duals.branches)coefficients[at++]=static_cast<int>(std::count(arcs.begin(),arcs.end(),a));
        }
        Key key{w.start.startKey,std::move(set),std::move(coefficients)};++out.candidateRoutes;
        // Collector lives per start, output IDs are global across all starts.
        const auto it=representatives.find(key);
        if(it!=representatives.end()) {
            auto& old=out.columns.at(it->second);
            if(checked.cost<old.cost || (checked.cost==old.cost && checked.route.customerSequence<old.route.customerSequence)) {
                old.cost=checked.cost;old.route=std::move(checked.route);
            }
        } else {
            if(out.columns.size()>=options.maxRoutes)throw RouteLimit{};
            const auto id=out.columns.size();representatives.emplace(std::move(key),id);
            out.columns.push_back({id,std::move(checked.route),checked.cost,-1});
        }
    }
    void direct(std::size_t id,const CompletionBounds& bound) {
        const auto& l=w.labels[id];const int sink=w.data.n()+1;
        if((l.vertex==0&&w.start.kind==StartKind::Origin)||l.pendingNext!=-1||!bound.allowed[l.vertex][sink]
            ||!w.rfAllowed(l.visited,true)||!w.arcAllowed(l.vertex,sink))return;
        const double distance=w.arc(l.vertex,sink);
        if(l.time+distance>w.data.stage.returnDepot.deadline+TOLERANCE)return;
        add(id,NO_LABEL,finite(l.cost+distance),finite(l.rc+distance-w.branchDual(l.vertex,sink)));
    }
};
// RouteOpt pricing/include/enumeration.hpp checks the opposite pricing
// labels before inserting an elementary extension. Both tables use the same
// closed node duals and start. Take the matching CG halves once or rebuild;
// never share an incomplete search or another vehicle's resource envelope.
struct NgCompletion final : CompletionGate {
    double split;
    bool byServiceStart{};
    EnumerationResult& out;
    Work& w;
    Work prefix;
    SearchWorkspace backStorage;
    BackwardSearch suffix;
    BucketGraph splitBins; // lower bounds only; adjacency is local to construction.

    NgCompletion(EnumerationResult& result,Work& exact,const PreparedStage& ng,PricingStatistics& stats,
                 PricingOptions& pricing,double meeting,const RmpDuals& supportDuals,DVRP_PricingController* price)
        :split(meeting),out(result),w(exact),prefix(ng,w.start,supportDuals,w.budget,stats,nullptr,&w.costs),
         suffix(prefix,backStorage,w.start.remainingCapacity,meeting,prefix.visitLimitCertified) {
        // Both ng halves share the exact same pricing resource policy,
        // including SINGLE_RESOURCE. Only the support may relax capacity.
        prefix.forwardLimit=meeting;
        out.enumerationStep="support_backward";
        byServiceStart=price && ClosedHalves::take(*price,ng,supportDuals,pricing.maxLabels,
                                                   prefix.workspace,backStorage,split);
        if(byServiceStart) {
            out.reusedLabels=prefix.labels.size()+backStorage.labels.size();
            stats.generatedLabels+=out.reusedLabels-2; // Both constructors counted the two source records.
        }
        const auto backGraph=buildBucketGraph(prefix,true);
        if(!byServiceStart)suffix.run(&backGraph);
        prefix.otherRetainedLabels=suffix.labels.size();
        out.enumerationStep="support_forward";
        const auto frontGraph=buildBucketGraph(prefix);
        if(!byServiceStart)runBucket(prefix,frontGraph);
        require(frontGraph.axis==BucketAxis::Completion && backGraph.axis==BucketAxis::Completion &&
                frontGraph.lower==backGraph.lower,"inconsistent completion time axes");
        splitBins.lower=frontGraph.lower;
        if(byServiceStart) {
            reindex(backStorage,backGraph);
            reindex(prefix.workspace,frontGraph);
            // The cold suffix.run already seals the initial backward bins.
            refresh<false>(backStorage);
        }
        // Match runLabelingForArcElimination: complete forward against
        // the initial suffix, then reverse against the refreshed prefix.
        // Work::retain already charges the initial suffix records.
        prefix.forwardLimit=INF;
        out.enumerationStep="last_forward";
        lastHalf<true>(prefix,prefix.workspace,frontGraph);
        refresh<true>(prefix.workspace);
        // BackwardSearch::retain reserves one prefix source. Charge
        // the rest of the now complete prefix without counting it twice.
        const auto cap=pricing.maxLabels;
        pricing.maxLabels-=prefix.labels.size()-1;
        suffix.meeting=-INF;
        out.enumerationStep="last_backward";
        lastHalf<false>(suffix,backStorage,backGraph);
        refresh<false>(backStorage);
        pricing.maxLabels=cap;
    }
    void reindex(SearchWorkspace& memory,const BucketGraph& graph) const {
        memory.buckets.clear();memory.buckets.resize(graph.buckets.size());
        for(std::size_t id=1;id<memory.labels.size();++id) {
            w.budget.checkHotLoop();
            auto& label=memory.labels[id];
            if(!label.active)continue;
            // A partial CG route has paid half the endpoint dual. The
            // interior customer, RCC, branch and Rank-1 terms are unchanged.
            label.rc=down(label.rc-.5*prefix.customerDual(label.vertex));
            auto bin=graph.timeBin(label.vertex,label.time);
            memory.buckets.at(bin*w.data.n()+label.vertex-1).labels.push_back(id);
        }
    }
    // Expansion changes the contents and order of only one side.
    // Rebuild rc2_bin and rc2_till_this_bin before using it as a bound.
    template<bool forward>
    void refresh(SearchWorkspace& memory) const {
        const auto count=splitBins.lower.size();
        for(int j=1;j<=w.data.n();++j) {
            double cumulative=INF;
            for(std::size_t i=0;i<count;++i) {
                w.budget.checkHotLoop();
                const auto b=forward?i:count-i-1;
                auto& bin=memory.buckets.at(b*w.data.n()+j-1);
                auto& ids=bin.labels;
                std::sort(ids.begin(),ids.end(),[&](auto a,auto b){
                    w.budget.checkDominance();
                    return memory.labels[a].rc<memory.labels[b].rc;
                });
                bin.minimumRc=ids.empty()?INF:memory.labels[ids.front()].rc;
                bin.prefixMinimumRc=cumulative=std::min(cumulative,bin.minimumRc);
            }
        }
    }
    // As in updateLabel<...,if_last_half,...>, a forward extension to
    // j AFTER the split must have a compatible suffix at j after it.
    // The opposite half covers that interval. Equality stays within
    // the initial halves. Use only sorted, fully scanned opposite bins.
    template<bool forward,class Search>
    void lastHalf(Search& search,SearchWorkspace& memory,const BucketGraph& graph) {
        auto& labels=memory.labels;
        for(std::size_t id=0;id<labels.size();++id) {
            w.budget.checkHotLoop();
            if(!labels[id].active)continue;
            auto extend=[&](int j) {
                auto candidate=search.extend(id,j,this);
                if(!candidate)return;
                const auto b=graph.timeBin(j,candidate->time);
                auto& bin=memory.buckets.at(b*w.data.n()+j-1);
                // No predecessor references survive an arena reallocation.
                search.insert(bin.labels,std::move(*candidate));
            };
            if(!id) {
                for(int j=1;j<=w.data.n();++j)extend(j);
            } else {
                const int i=labels[id].vertex;
                for(int j:graph.at(i,graph.timeBin(i,labels[id].time)).bucketArcs)extend(j);
            }
        }
    }
    // A feasible elementary route is ng-feasible. Upon exact dominance the
    // replacement has at least as much residual resource, subset memory and
    // sufficient reduced-cost compensation for *any* continuation. In
    // particular it can still join this particular complementary half.
    template<bool forward>
    bool possible(const SearchWorkspace& pool,const Label& parent,int j,double time) const {
        const int i=parent.vertex;
        const int from=forward?i:j,to=forward?j:i;
        const double bridge=down(down(w.arc(from,to)-w.branchDual(from,to))-w.cutDual(from,to));
        const double base=down(parent.rc+bridge),limit=out.reducedCostThreshold;
        const auto& lookup=forward?backStorage:prefix.workspace;
        const auto start=splitBins.bin(forward?std::max(0.,time-TOLERANCE):time+TOLERANCE);
        const auto count=forward?splitBins.lower.size()-start:start+1;
        for(std::size_t i=0;i<count;++i) {
            w.budget.checkDominance();
            const auto b=forward?start+i:start-i;
            const auto& bin=lookup.buckets.at(b*w.data.n()+j-1);
            if(bin.prefixMinimumRc==INF || down(base+bin.prefixMinimumRc)>limit)break;
            if(bin.minimumRc==INF || down(base+bin.minimumRc)>limit)continue;
            for(auto id:bin.labels) {
                w.budget.checkDominance();++out.completionChecks;
                const auto& opposite=lookup.labels[id];
                double rc=down(base+opposite.rc);
                if(rc>limit)break;
                if(forward?time>opposite.time+TOLERANCE:opposite.time>time+TOLERANCE)continue;
                // A cheaper dominating ng substitute may have a larger load.
                // Never reject it on a dimension relaxed in the support.
                if((!prefix.duals.relaxCapacity && parent.load+opposite.load>w.start.remainingCapacity+TOLERANCE) ||
                   (parent.visited&opposite.visited).any())continue;
                if(forward?w.lm.concatenate(rc,limit,pool,parent,backStorage,opposite)
                          :w.lm.concatenate(rc,limit,prefix.workspace,opposite,pool,parent))return true;
            }
        }
        ++out.completionPrunes;
        return false;
    }
    bool accepts(bool forward,const SearchWorkspace& pool,const Label& parent,
                 int customer,double time) const override {
        // Only last-half expansion skips the part already built in the
        // initial pass. Elementary extensions always check the other side.
        if(&pool==&prefix.workspace || &pool==&backStorage) {
            const double boundary=byServiceStart ?
                finite(split+w.data.stage.customers.at(customer-1).serviceTime):split;
            // Addition may round a strict crossing to the boundary. Keep
            // that narrow band even if the opposite half has no match yet.
            if(byServiceStart && std::abs(time-boundary)<=TOLERANCE)return true;
            if(forward?time<=boundary:time>=boundary)return false;
        }
        if(forward)return possible<true>(pool,parent,customer,time);
        return possible<false>(pool,parent,customer,time);
    }
};

void enumerateStart(Work& w,EnumerationResult& out,const EnumerationOptions& options,double threshold,
                    const PreparedStage* ng,PricingStatistics& completionStats,PricingOptions& pricing,
                    const RmpDuals& supportDuals,DVRP_PricingController* price) {
    const int n=w.data.n();const double meeting=w.start.startTime+(w.data.stage.returnDepot.deadline-w.start.startTime)*.5;
    w.forwardLimit=meeting;
    out.enumerationStep="bounds";
    CompletionBounds bounds(w,threshold,out);
    std::optional<NgCompletion> table;
    if(ng) {
        // The per-start budget refers to pricing. While constructing the
        // lookup reserve the already retained elementary source; afterwards
        // keep both lookup arenas charged during elementary enumeration.
        if(pricing.maxLabels<=w.labels.size())
            throw Interrupted{PricingStatus::ResourceLimit,"no space for completion labels"};
        pricing.maxLabels-=w.labels.size();
        // Both directions here are dedicated to the same start. Unlike
        // shared CG suffixes, they use the same visit-limit certificate.
        pricing.resourceCertifiedVisitDominance=true;
        table.emplace(out,w,*ng,completionStats,pricing,meeting,supportDuals,price);
        pricing.resourceCertifiedVisitDominance=false;
        // Arc elimination in this start's improvement domain only. After both
        // last halves, a qualifying elementary route has an ng prefix at i
        // and suffix at j (or cheaper dominators). Minimize each independently
        // over all time bins; ignoring incompatible pairs and nonnegative
        // carry costs can only weaken this lower bound. Never export this
        // mask to full-domain pricing, or across start keys.
        const auto last=(table->splitBins.lower.size()-1)*n;
        for(int i=1;i<=n;++i) {
            w.budget.check();
            const double left=table->prefix.workspace.buckets[last+i-1].prefixMinimumRc;
            if(!std::isfinite(left))continue;
            for(int j=1;j<=n;++j)if(i!=j && bounds.allowed[i][j]) {
                const double right=table->backStorage.buckets[j-1].prefixMinimumRc;
                if(!std::isfinite(right))continue;
                const double bridge=down(down(w.arc(i,j)-w.branchDual(i,j))-w.cutDual(i,j));
                if(down(down(left+bridge)+right)>threshold+TOLERANCE) {
                    bounds.allowed[i][j]=false;++out.fixedArcs;
                }
            }
        }
        const auto retained=table->prefix.labels.size()+table->suffix.labels.size();
        pricing.maxLabels=options.maxLabels-retained;
    }
    const CompletionGate* gate=table?&*table:nullptr;
    out.enumerationStep="elementary_backward";
    SearchWorkspace backMemory;
    BackwardSearch back(w,backMemory,w.start.remainingCapacity,meeting);
    BranchSignature signatures(w);
    std::vector<Signature> backSignatures{signatures.empty()},frontSignatures{signatures.empty()};
    std::vector<SetLabels> backSets(n+2),frontSets(n+2);
    std::deque<std::size_t> queue{0};
    // Store all nondominated representatives WITHIN the SAME complete set.
    // The extra true-cost condition makes representative replacement valid in
    // the final integer model, even when cut coefficients depend on sequence.
    while(!queue.empty()) {
        w.budget.check();const auto id=queue.front();queue.pop_front();
        if(!back.labels[id].active)continue;
        for(int j=1;j<=n;++j)if(bounds.allowed[j][back.labels[id].vertex])if(auto next=back.extend(id,j,gate)) {
            const auto remaining=n-static_cast<int>(next->visits);
            if(!std::isfinite(bounds.toHead[remaining][j])||down(next->rc+bounds.toHead[remaining][j])>threshold){++out.boundPrunes;continue;}
            auto signature=signatures.extend(backSignatures[id],j,back.labels[id].vertex);
            auto& group=backSets[j][next->visited];bool dominated=false;
            for(auto other:group)if(back.labels[other].active&&backSignatures[other]==signature
                &&back.labels[other].cost<=next->cost&&back.dominates(back.labels[other],*next)){dominated=true;break;}
            if(dominated)continue;
            for(auto other:group)if(back.labels[other].active&&backSignatures[other]==signature
                &&next->cost<=back.labels[other].cost&&back.dominates(*next,back.labels[other]))back.labels[other].active=false;
            const auto retained=back.retain(std::move(*next));backSignatures.push_back(std::move(signature));
            group.push_back(retained);queue.push_back(retained);
        }
    }
    w.otherRetainedLabels=back.labels.size();
    out.enumerationStep="elementary_forward";
    // Time is service completion here. The split is strict: equality
    // extends the prefix; the first later arc is recorded by Work::extend.
    // Do not enable the pricing half-arc convention for this enumeration.
    pricing.frontierJoins=table.has_value();
    Collector collector{w,back,out,options,threshold,{},signatures,frontSignatures,backSignatures,table.has_value()};
    queue.push_back(0);
    while(!queue.empty()) {
        w.budget.check();const auto id=queue.front();queue.pop_front();
        if(!w.labels[id].active)continue;
        collector.direct(id,bounds);
        for(int j=1;j<=n;++j)if(bounds.allowed[w.labels[id].vertex][j])if(auto next=w.extend(id,j,gate)) {
            const auto remaining=n-static_cast<int>(next->visits);
            if(!std::isfinite(bounds.suffix[remaining][j])||down(next->rc+bounds.suffix[remaining][j])>threshold){++out.boundPrunes;continue;}
            auto signature=signatures.extend(frontSignatures[id],w.labels[id].vertex,j);
            auto& group=frontSets[j][next->visited];bool dominated=false;
            for(auto other:group)if(w.labels[other].active&&frontSignatures[other]==signature
                &&w.labels[other].cost<=next->cost&&w.dominates(w.labels[other],*next)){dominated=true;break;}
            if(dominated)continue;
            for(auto other:group)if(w.labels[other].active&&frontSignatures[other]==signature
                &&next->cost<=w.labels[other].cost&&w.dominates(*next,w.labels[other]))w.labels[other].active=false;
            const auto retained=w.retain(std::move(*next));frontSignatures.push_back(std::move(signature));
            group.push_back(retained);queue.push_back(retained);
        }
    }
    pricing.frontierJoins=false;
    out.enumerationStep="joins";
    // As in concatenateRoutesPriorForwardInEnumeration, rebuild the bounds
    // from the elementary tails, not the ng labels used during expansion.
    const auto bins=table?table->splitBins.lower.size():1;
    backMemory.buckets.resize(bins*n);
    for(std::size_t id=1;id<back.labels.size();++id) {
        w.budget.checkHotLoop();
        const auto& tail=back.labels[id];
        if(!tail.active)continue;
        const auto b=table?table->splitBins.timeBin(tail.vertex,tail.time):0;
        backMemory.buckets[b*n+tail.vertex-1].labels.push_back(id);
    }
    if(table)table->refresh<false>(backMemory);
    else for(auto& bucket:backMemory.buckets)
        std::sort(bucket.labels.begin(),bucket.labels.end(),[&](auto a,auto b){return back.labels[a].rc<back.labels[b].rc;});
    const auto join=[&](std::size_t id,int j) {
        const auto& front=w.labels[id];
        w.budget.checkHotLoop();if(!bounds.allowed[front.vertex][j]||!w.arcAllowed(front.vertex,j)
            ||(front.pendingNext!=-1&&front.pendingNext!=j))return;
        const auto& c=w.data.stage.customers[j-1];const double distance=w.arc(front.vertex,j);
        const double earliest=finite(std::max(front.time+distance,c.readyTime)+c.serviceTime);
        const double bridge=finite(distance-w.branchDual(front.vertex,j)-w.cutDual(front.vertex,j));
        const auto first=table?table->splitBins.timeBin(j,earliest):0;
        for(auto k=first;k<bins;++k) {
            const auto& bin=backMemory.buckets[k*n+j-1];
            if(table) {
                // Same sum as the pair test; keep ties. The remaining lm
                // carry is nonnegative, including per-start memories.
                if(bin.prefixMinimumRc==INF || finite(front.rc+bridge+bin.prefixMinimumRc)>threshold)break;
                if(bin.minimumRc==INF || finite(front.rc+bridge+bin.minimumRc)>threshold)continue;
            }
            for(auto tail:bin.labels) {
                w.budget.checkDominance();++out.joinChecks;const auto& b=back.labels[tail];
                double rc=finite(front.rc+bridge+b.rc);if(rc>threshold)break;
                if(earliest>b.time||front.load+b.load>w.start.remainingCapacity+TOLERANCE
                    ||(front.visited&b.visited).any()||(b.pendingNext!=-1&&b.pendingNext!=front.vertex))continue;
                w.lm.concatenate(rc,INF,w.workspace,front,back.memory,b);
                collector.add(id,tail,finite(front.cost+distance+b.cost),rc);
            }
        }
    };
    if(table) {
        for(const auto& arc:w.frontier)
            if(w.labels[arc.parent].active)join(arc.parent,arc.next);
    } else {
        for(std::size_t id=0;id<w.labels.size();++id)if(w.labels[id].active)
            for(int j=1;j<=n;++j)join(id,j);
    }
    if(table) {
        out.enumerationStep="recover";
        collector.emit();
    }
}
}

EnumerationResult enumerateImprovingRoutes(std::shared_ptr<const StageData> data,const RootCgResult& cg,
    double upper,const EnumerationOptions& options,double remainingSeconds,DVRP_PricingController* price,
    const IntegerWitness* witness) {
    const auto began=Clock::now();EnumerationResult out;PricingStatistics stats;
    PricingStatistics completionStats;
    try {
        require(data!=nullptr,"enumeration null stage data");
        require(std::isfinite(upper)&&upper>=0,"enumeration invalid verified upper bound");
        require(std::isfinite(remainingSeconds)&&remainingSeconds>=0&&std::isfinite(options.timeLimitSeconds)
            &&options.timeLimitSeconds>=0&&std::isfinite(options.maxRelativeGap)&&options.maxRelativeGap>=0,"enumeration invalid budget");
        if(!options.enabled){out.message="enumeration disabled";return out;}
        if(cg.status!=RootCgStatus::LpConverged||!cg.snapshot||!cg.snapshot->bound||!cg.snapshot->lp.duals
            ||cg.snapshot->lp.phase!=RmpPhase::Cost) {out.message="requires closed Cost LP";return out;}
        const auto& lp=cg.snapshot->lp;const auto& bound=*cg.snapshot->bound;const auto& duals=*lp.duals;
        require(cg.data==data,"enumeration closure belongs to different stage data");
        require(lp.stageId==data->stage.stageId&&bound.stageId==lp.stageId&&cg.stageId==lp.stageId
            &&lp.modelRevision==bound.modelRevision&&duals.modelRevision==lp.modelRevision
            &&lp.stamp==bound.stamp&&duals.stamp==lp.stamp&&cg.stamp==lp.stamp
            &&lp.context==bound.context&&duals.context==lp.context&&cg.context==lp.context
            &&bound.phase==RmpPhase::Cost&&duals.phase==RmpPhase::Cost&&!duals.heuristicOnly
            &&lp.cuts==bound.cuts&&duals.cuts==lp.cuts&&duals.ng==lp.ng
            &&cg.cuts==lp.cuts&&cg.ng==lp.ng&&lp.status==RmpLpStatus::OptimalRmp
            &&lp.artificialSum&&std::abs(*lp.artificialSum)<=TOLERANCE,"enumeration stale closure certificate");
        require(std::isfinite(bound.lowerBound)&&std::isfinite(bound.minimumReducedCost)
            &&std::isfinite(bound.rcRoundingGuard)&&bound.rcRoundingGuard>=0,"enumeration invalid bound");
        validateCutDuals(lp.cuts,duals);
        out.stageId=lp.stageId;out.modelRevision=lp.modelRevision;out.stamp=lp.stamp;out.context=lp.context;
        out.upperBound=upper;out.certifiedLowerBound=bound.lowerBound;
        if(upper-bound.lowerBound>options.maxRelativeGap*std::max(1.,std::abs(upper))) {
            out.message="improving-domain relative gap exceeds trigger";return out;
        }
        const double delta=std::min(0.,bound.minimumReducedCost-bound.rcRoundingGuard);
        // With <= cuts and nonnegative route variables, c(x)>=D+sum rc*x.
        // There are <=m routes. For a selected r: c(x)>=L+rc(r)-delta.
        // A scalar-only caller can request a tie-inclusive pool. The BP
        // caller may additionally prove a stage incumbent on the 0.1 grid:
        // then, as in BbNode::calculateOptimalGap, only cheaper covers matter.
        double target=upper;
        if(witness) {
            const auto& stage=data->stage;
            require(witness->stageId==stage.stageId && witness->routeCost==upper,"wrong grid incumbent");
            // A sibling witness is a global cutoff, not feasible evidence
            // for this branch. Ignore fixedCostAfterTau in both LP and UB.
            const auto check=validateIntegerRoutes(stage,BranchContext{},witness->routes);
            require(check.routeCost==upper,"unchecked grid incumbent cost");
            const double error=std::max(1e-8,64*std::numeric_limits<double>::epsilon()*
                (2.*stage.customers.size()+stage.externalStarts.size()+4.)*(upper+1.));
            if(error<.01 && std::abs(upper-std::round(upper*10.)/10.)<=error)
                target=std::nextafter(upper-.1+2*error,INF);
        }
        const double guard=std::max(TOLERANCE,finite(bound.rcRoundingGuard*double(data->n()+3)));
        out.reducedCostThreshold=std::nextafter(finite(target-bound.lowerBound+delta+guard),INF);
        PricingOptions pricing;pricing.timeLimitSeconds=std::min(remainingSeconds,options.timeLimitSeconds);
        pricing.maxLabels=options.maxLabels;pricing.level=PricingLevel::Exact;
        Budget budget{began,pricing};budget.check();
        PreparedStage prepared(data,lp.context);prepared.cuts=lp.cuts;
        std::optional<PreparedStage> support;
        if(options.ngCompletion&&lp.ng) {
            budget.completionPolling=true;
            support.emplace(data,lp.context);support->cuts=lp.cuts;support->ng=lp.ng;
        }
        // In ng nodes, retain explicit branch-row prices but give enumeration
        // full visit memory. This temporary state is NEVER installed in the LP.
        if(lp.ng)prepared.ng=fullNgState(*lp.ng);
        auto physicalDuals=duals;physicalDuals.relaxCapacity=false;
        const RoundCosts costs(prepared,physicalDuals,budget);
        std::vector<const StartSpec*> starts{&data->stage.originStart};
        for(const auto& start:data->stage.externalStarts)starts.push_back(&start);
        for(const auto* start:starts) {
            pricing.maxLabels=options.maxLabels;
            budget.check();SearchWorkspace storage;Work work(prepared,*start,physicalDuals,budget,stats,&storage,&costs);
            enumerateStart(work,out,options,out.reducedCostThreshold,support?&*support:nullptr,
                           completionStats,pricing,duals,price);++out.startsCompleted;
        }
        budget.check();out.status=EnumerationStatus::Complete;
        out.enumerationStep="done";
        out.message="complete elementary improving-domain representatives; all starts finished";
    } catch(const Interrupted& e) {
        out.status=e.status==PricingStatus::TimeLimit?EnumerationStatus::TimeLimit:EnumerationStatus::ResourceLimit;out.message=e.message;
    } catch(const RouteLimit&) {out.status=EnumerationStatus::ResourceLimit;out.message="enumeration route cap";
    } catch(const std::bad_alloc&) {out.status=EnumerationStatus::ResourceLimit;out.message="enumeration allocation limit";
    } catch(const std::exception& e) {out.status=EnumerationStatus::Error;out.message=e.what();}
    if(out.status!=EnumerationStatus::Complete)out.columns.clear();
    out.completionLabels=completionStats.generatedLabels;
    out.generatedLabels=stats.generatedLabels;out.dominanceChecks=stats.dominanceChecks;
    out.seconds=std::chrono::duration<double>(Clock::now()-began).count();return out;
}
}
