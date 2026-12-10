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
        labels.clear();memory.lmStates.clear();memory.pending.clear();
        memory.vertexLabels.resize(w.data.n()+2);
        for(auto& ids:memory.vertexLabels)ids.clear();
        Label sink;sink.vertex=w.data.n()+1;
        // Account for the SAME final-return tolerance used by forward complete().
        sink.time=finite(w.data.stage.returnDepot.deadline+TOLERANCE);
        retain(sink);
    }
    unsigned char BackwardSearch::residue(const Label& l,std::size_t cut) const {
        return l.lmState==NO_LABEL?0:memory.lmStates.at(l.lmState*w.lmPenalties.size()+cut);
    }
    std::optional<Label> BackwardSearch::extend(std::size_t child,int j) {
        w.budget.checkSearch();const auto& previous=labels.at(child);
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
        if(time<meeting || time<c.readyTime+c.serviceTime || (!w.duals.relaxCapacity && load>capacity+TOLERANCE))return {};
        Label next;next.vertex=j;next.visits=previous.visits+1;next.pendingNext=pending;
        next.time=time;next.load=load;next.cost=finite(previous.cost+length);
        next.rc=finite(finite(previous.rc+w.weight*length)-w.customerDual(j)-w.branchDual(j,previous.vertex));
        if(w.data.cuts)next.rc=finite(next.rc-w.cutDual(j,previous.vertex));
        next.visited=previous.visited;
        if(w.data.ng)next.visited &= w.data.ng->neighborhoods.at(j);
        next.visited.set(j);next.predecessor=child;
        const auto width=w.lmPenalties.size(),row=labels.size();
        if(width) {
            if(row>=memory.lmStates.max_size()/width)
                throw Interrupted{PricingStatus::ResourceLimit,"backward lm residue storage limit"};
            memory.lmStates.resize((row+1)*width);
            auto first=memory.lmStates.begin()+row*width;
            std::fill(first,first+width,0);
            for(const auto& visit:w.lmVisits[j]) {
                const int sum=int(residue(previous,visit.cut))+visit.multiplier;
                const int denominator=w.lmDenominators[visit.cut];
                first[visit.cut]=static_cast<unsigned char>(sum%denominator);
                next.rc=finite(next.rc+w.lmPenalties[visit.cut]*(sum/denominator));
            }
            if(!w.lmArcVisits.empty())for(const auto& visit:w.lmArcVisits[j]) {
                // Backward residue describes the first connected memory segment
                // of the suffix. Breaking j->next starts a new head at u_j;
                // the already charged suffix carries must NOT be erased.
                const int tail=w.lmArcRetains(visit.cut,j,previous.vertex)?int(residue(previous,visit.cut)):0;
                const int sum=visit.multiplier+tail,denominator=w.lmDenominators[visit.cut];
                first[visit.cut]=static_cast<unsigned char>(sum%denominator);
                next.rc=finite(next.rc+w.lmPenalties[visit.cut]*(sum/denominator));
            }
            next.lmState=row;
        }
        return next;
    }
    bool BackwardSearch::dominates(const Label& a,const Label& b) {
        w.budget.checkDominance();++w.stats.dominanceChecks;
        if(a.vertex!=b.vertex || a.pendingNext!=b.pendingNext || a.rc>b.rc)return false;
        if(w.budget.options.level==PricingLevel::Light)return true;
        if(a.time<b.time || (!w.duals.relaxCapacity && a.load>b.load))return false;
        if(w.budget.options.level==PricingLevel::Heavy)return true;
        if(w.data.ng) {
            if(visitLimitCertified)++w.stats.visitComparisonsSkipped;
            else if(a.visits>b.visits)return false;
        }
        if((a.visited & ~b.visited).any())return false;
        double value=a.rc;
        for(std::size_t c=0;c<w.lmPenalties.size();++c) {
            if(residue(a,c)>residue(b,c))value=finite(value+w.lmPenalties[c]);
            if(value>b.rc)return false;
        }
        if(visitLimitCertified && a.visits>b.visits)++w.stats.backwardReverseVisitDominations;
        return true;
    }
    std::size_t BackwardSearch::retain(Label l) {
        w.budget.checkSearch();
        // Reserve the forward source record too; two directions share one quota.
        if(w.budget.options.maxLabels<=labels.size()+1)
            throw Interrupted{PricingStatus::ResourceLimit,"bidirectional retained label budget exceeded"};
        if(w.budget.options.level!=PricingLevel::Exact && labels.size()>=w.budget.heuristicLabelLimit())
            throw HeuristicQuotaReached{};
        const auto id=labels.size(),width=w.lmPenalties.size();
        if(width && l.lmState==NO_LABEL) {
            if(id>=memory.lmStates.max_size()/width)
                throw Interrupted{PricingStatus::ResourceLimit,"backward lm residue storage limit"};
            memory.lmStates.resize((id+1)*width,0);l.lmState=id;
        }
        labels.push_back(std::move(l));++w.stats.generatedLabels;++w.stats.backwardLabels;
        w.stats.peakRetainedLabels=std::max(w.stats.peakRetainedLabels,labels.size()+1);
        return id;
    }
    std::optional<std::size_t> BackwardSearch::insert(std::vector<std::size_t>& list,Label next) {
        for(auto id:list)if(labels[id].active && dominates(labels[id],next))return {};
        if(w.budget.options.level!=PricingLevel::Exact) {
            // Keep the previous valid suffix if comparison/retention hits a
            // soft quota. Partial joins must not lose both old and new labels.
            std::vector<std::size_t> replaced;
            for(auto id:list)if(labels[id].active && dominates(next,labels[id]))replaced.push_back(id);
            const auto id=retain(std::move(next));
            for(auto old:replaced)labels[old].active=false;
            list.erase(std::remove_if(list.begin(),list.end(),[&](auto old){return !labels[old].active;}),list.end());
            list.push_back(id);return id;
        }
        for(auto id:list)if(labels[id].active && dominates(next,labels[id]))labels[id].active=false;
        list.erase(std::remove_if(list.begin(),list.end(),[&](auto id){return !labels[id].active;}),list.end());
        const auto id=retain(std::move(next));list.push_back(id);return id;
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
        auto put=[&](Label next) {
            auto& bucket=at(next.vertex,graph->bin(next.time));
            if(auto id=insert(bucket.labels,std::move(next)))bucket.pending.push_back(*id);
        };
        labels[0].extended=true;++w.stats.extendedLabels;
        for(int j=1;j<=w.data.n();++j)if(auto next=extend(0,j))put(std::move(*next));
        for(std::size_t b=graph->lower.size();b>0;) {
            --b;
            for(int c=0;c<int(graph->order[b].size());++c) {
                bool more;
                do {
                    more=false;++w.stats.sccPasses;
                    for(int i:graph->order[b][c]) {
                        auto& bucket=at(i,b);
                        while(bucket.cursor<bucket.pending.size()) {
                            w.budget.checkSearch();more=true;const auto id=bucket.pending[bucket.cursor++];
                            if(!labels[id].active || labels[id].extended)continue;
                            bool dominated=false;
                            for(std::size_t k=b+1;k<graph->lower.size() && !dominated;++k) {
                                const auto& later=at(i,k);
                                if(later.prefixMinimumRc>labels[id].rc){++w.stats.boundSkips;break;}
                                for(auto other:later.labels) {
                                    if(labels[other].rc>labels[id].rc)break;
                                    if(labels[other].active && dominates(labels[other],labels[id])){dominated=true;break;}
                                }
                            }
                            if(dominated){labels[id].active=false;++w.stats.crossBinDominated;continue;}
                            labels[id].extended=true;++w.stats.extendedLabels;
                            for(int j:graph->at(i,b).bucketArcs)if(auto next=extend(id,j)) {
                                const auto target=graph->bin(next->time);
                                if(target>b || (target==b && graph->componentRank[b][j]<c))
                                    throw std::runtime_error("backward extension entered finished bin/SCC");
                                if(target<b)++w.stats.crossBinExtensions;
                                put(std::move(*next));
                            }
                        }
                    }
                }while(more);
            }
            for(int i=1;i<=w.data.n();++i) {
                auto& bucket=at(i,b);auto& ids=bucket.labels;
                ids.erase(std::remove_if(ids.begin(),ids.end(),[&](auto id){return !labels[id].active;}),ids.end());
                std::sort(ids.begin(),ids.end(),[&](auto a,auto c){w.budget.check();return labels[a].rc==labels[c].rc?a<c:labels[a].rc<labels[c].rc;});
                bucket.minimumRc=ids.empty()?INF:labels[ids.front()].rc;
                bucket.prefixMinimumRc=b+1<graph->lower.size()?std::min(bucket.minimumRc,at(i,b+1).prefixMinimumRc):bucket.minimumRc;
            }
        }
    }
}
