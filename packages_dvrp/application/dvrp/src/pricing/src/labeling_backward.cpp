/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP backward adaptation of pricing_functors.hpp and run_labeling.hpp.
 * time = latest service COMPLETION; predecessor points towards the return depot.
 * Branch/RCC costs keep the actual forward arc direction. */
#include "bidirectional_internal.hpp"
#include <algorithm>
#include <cmath>

namespace RouteOpt::Application::DVRP::PricingDetail {
    namespace {
        double finite(double x) {
            if(!std::isfinite(x))throw std::runtime_error("nonfinite backward arithmetic");
            return x;
        }
    }
    BackwardSearch::BackwardSearch(const Work& rules,SearchWorkspace& storage,double cap,double split,bool certifiedVisits)
        :w(rules),memory(storage),labels(storage.labels),capacity(cap),meeting(split),visitLimitCertified(certifiedVisits) {
        memory.clearLabels();memory.pending.clear();
        memory.vertexLabels.resize(w.data.n()+2);
        for(auto& ids:memory.vertexLabels)ids.clear();
        Label sink;sink.vertex=w.data.n()+1;
        // Account for the SAME final-return tolerance used by forward complete().
        sink.time=finite(w.data.stage.returnDepot.deadline+TOLERANCE);
        retain(sink);
    }
    std::optional<Label> BackwardSearch::extend(std::size_t child,int j,const CompletionGate* gate) {
        w.budget.checkHotLoop();const auto& previous=labels.at(child);
        if(previous.visited.test(j) || (w.data.ng && previous.visits>=std::size_t(w.data.n())))return {};
        if(previous.pendingNext!=-1 && previous.pendingNext!=j)return {};
        if(w.bannedCustomers.test(j) || !w.arcAllowed(j,previous.vertex))return {};
        int pending=-1;
        for(int neighbor:w.requiredNeighbors[j])if(neighbor!=previous.vertex) {
            if(pending!=-1 || previous.visited.test(neighbor))return {};
            pending=neighbor;
        }
        const auto& c=w.data.stage.customers.at(j-1);
        const double length=w.arc(j,previous.vertex);
        const double service=previous.vertex<=w.data.n()?w.data.stage.customers[previous.vertex-1].serviceTime:0.;
        const double time=std::min(finite(c.dueDate+TOLERANCE+c.serviceTime),finite(previous.time-service-length));
        const double load=finite(previous.load+c.demand);
        // Use the same service-start split as forward. Compare completions
        // directly to avoid cancellation at a crossing with long service.
        const auto minCompletion=w.budget.options.routeoptSupply?meeting+c.serviceTime:meeting;
        const bool seed=w.budget.options.routeoptSupply && child==0;
        const double limit=seed?std::max(capacity,seedCapacity):capacity;
        if((!seed && time<minCompletion) || time<c.readyTime+c.serviceTime ||
           (!w.duals.relaxCapacity && load>limit+TOLERANCE))return {};
        if(gate && !gate->accepts(false,memory,previous,j,time))return {};
        Label next;next.vertex=j;next.visits=previous.visits+1;next.pendingNext=pending;
        next.time=time;next.load=load;next.cost=finite(previous.cost+length);
        if(!w.costs.arcPrices.empty())next.rc=finite(previous.rc+w.arcPrice(j,previous.vertex,length));
        else {
            next.rc=finite(finite(previous.rc+w.weight*length)-w.customerDual(j)-w.branchDual(j,previous.vertex));
            if(w.data.cuts)next.rc=finite(next.rc-w.cutDual(j,previous.vertex));
        }
        next.visited=previous.visited;
        if(w.data.ng)next.visited &= w.data.ng->neighborhoods.at(j);
        next.visited.set(j);next.predecessor=child;
        // Rank-1 memory uses undirected edges. The same transition therefore
        // computes the head residue of the suffix, preserving previous carries.
        if(!w.lm.rules.empty())w.lm.extend(memory,previous,next);
        return next;
    }
    bool BackwardSearch::dominates(const Label& a,const Label& b) {
        if(a.vertex==b.vertex && a.rc<=w.budget.dominanceLimit(b.rc))return dominanceCore(a,b);
        w.budget.checkDominance();++w.stats.dominanceChecks;
        return false;
    }
    bool BackwardSearch::dominanceCore(const Label& a,const Label& b) {
        assert(a.vertex==b.vertex && a.rc<=w.budget.dominanceLimit(b.rc));
        w.budget.checkDominance();++w.stats.dominanceChecks;
        if(a.pendingNext!=b.pendingNext)return false;
        if(w.budget.options.level==PricingLevel::Light)return true;
        if(a.time<b.time || (!w.duals.relaxCapacity && a.load>b.load))return false;
        if(w.budget.options.level==PricingLevel::Heavy)return true;
        if(w.data.ng) {
            if(visitLimitCertified)++w.stats.visitComparisonsSkipped;
            else if(a.visits>b.visits)return false;
        }
        if(((a.visited & b.visited) ^ a.visited).any())return false;
        if(a.lmCount && !w.lm.dominates(memory,a,b))return false;
        if(visitLimitCertified && a.visits>b.visits)++w.stats.backwardReverseVisitDominations;
        return true;
    }
    std::size_t BackwardSearch::retain(Label l) {
        w.budget.checkHotLoop();
        // Reserve the forward source record too; two directions share one quota.
        if(w.budget.options.maxLabels<=labels.size()+1)
            throw Interrupted{PricingStatus::ResourceLimit,"bidirectional retained label budget exceeded"};
        if(w.budget.options.level!=PricingLevel::Exact && labels.size()>=w.budget.heuristicLabelLimit())
            throw HeuristicQuotaReached{};
        const auto id=labels.size();
        labels.push_back(std::move(l));++w.stats.generatedLabels;++w.stats.backwardLabels;
        w.stats.peakRetainedLabels=std::max(w.stats.peakRetainedLabels,labels.size()+1);
        return id;
    }
    std::optional<std::size_t> BackwardSearch::insert(std::vector<std::size_t>& list,Label next) {
        return insertUndominated(*this,memory,w.budget,list,std::move(next));
    }
    void BackwardSearch::run(const BucketGraph* graph) {
        Timer all(w.stats.searchSeconds),direction(w.stats.backwardSeconds);
        if(!graph) {
            memory.pending.push_back(0);
            while(!memory.pending.empty()) {
                w.budget.checkSearch();const auto id=memory.pending.front();memory.pending.pop_front();
                if(!labels[id].active || labels[id].extended)continue;
                labels[id].extended=true;++w.stats.extendedLabels;
                for(int j=1;j<=w.data.n();++j)if(auto next=extend(id,j))
                    if(auto at=insert(memory.vertexLabels[j],std::move(*next)))memory.pending.push_back(*at);
            }
            return;
        }
        auto& buckets=memory.buckets;buckets.resize(graph->buckets.size());
        for(auto& b:buckets){w.budget.check();b.labels.clear();b.pending.clear();b.cursor=0;b.minimumRc=b.prefixMinimumRc=INF;}
        auto at=[&](int i,std::size_t b)->Bucket& {return buckets.at(b*w.data.n()+i-1);};
        auto put=[&](Label next,std::size_t b) {
            auto& bucket=at(next.vertex,b);
            if(auto id=insert(bucket.labels,std::move(next)))bucket.pending.push_back(*id);
        };
        labels[0].extended=true;++w.stats.extendedLabels;
        for(int j=1;j<=w.data.n();++j)if(auto next=extend(0,j)) {
            const auto target=graph->backwardBin(*next);
            put(std::move(*next),target);
        }
        for(std::size_t b=graph->lower.size();b>0;) {
            --b;
            for(int c=0;c<int(graph->order[b].size());++c) {
                bool more;
                do {
                    more=false;++w.stats.sccPasses;
                    for(int i:graph->order[b][c]) {
                        auto& bucket=at(i,b);
                        while(bucket.cursor<bucket.pending.size()) {
                            w.budget.checkHotLoop();more=true;const auto id=bucket.pending[bucket.cursor++];
                            if(!labels[id].active || labels[id].extended)continue;
                            bool dominated=false;
                            const double limit=w.budget.dominanceLimit(labels[id].rc);
                            for(std::size_t k=b+1;k<graph->lower.size() && !dominated;++k) {
                                const auto& later=at(i,k);
                                if(later.prefixMinimumRc>limit){++w.stats.boundSkips;break;}
                                for(auto other:later.labels) {
                                    if(labels[other].rc>limit)break;
                                    if(labels[other].active && dominanceCore(labels[other],labels[id])){dominated=true;break;}
                                }
                            }
                            if(dominated) {
                                labels[id].extended=true;
                                if(!w.budget.options.routeoptSupply)labels[id].active=false;
                                ++w.stats.crossBinDominated;continue;
                            }
                            labels[id].extended=true;++w.stats.extendedLabels;
                            for(int j:graph->at(i,b).bucketArcs)if(auto next=extend(id,j)) {
                                const auto target=graph->backwardBin(*next);
                                if(target>b || (target==b && graph->componentRank[b][j]<c))
                                    throw std::runtime_error("backward extension entered finished bin/SCC");
                                if(target<b)++w.stats.crossBinExtensions;
                                put(std::move(*next),target);
                            }
                        }
                    }
                }while(more);
            }
            for(int i=1;i<=w.data.n();++i) {
                auto& bucket=at(i,b);auto& ids=bucket.labels;
                ids.erase(std::remove_if(ids.begin(),ids.end(),[&](auto id){return !labels[id].active;}),ids.end());
                if(w.budget.options.routeoptSupply)sealAlignedBin(ids,labels,w.budget);
                else std::sort(ids.begin(),ids.end(),[&](auto a,auto c) {
                    w.budget.check();
                    return labels[a].rc==labels[c].rc?a<c:labels[a].rc<labels[c].rc;
                });
                bucket.minimumRc=ids.empty()?INF:labels[ids.front()].rc;
                bucket.prefixMinimumRc=b+1<graph->lower.size()?std::min(bucket.minimumRc,at(i,b+1).prefixMinimumRc):bucket.minimumRc;
            }
            w.budget.finishBin();
            if(w.budget.options.routeoptSupply)w.budget.checkSearch();
        }
    }
}
