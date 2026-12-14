/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Copied/adapted organization: set_resource_in_bucket_graph.hpp and
 * get_topological_order.hpp (Kosaraju, condensation, topological order per bin).
 * DVRP uses double completion times, a distinct source/sink, and includes ALL
 * isolated nodes/components. No paper-wide Phi graph or reduced-cost arc fixing. */
#include "pricing_internal.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace RouteOpt::Application::DVRP::PricingDetail {
    std::size_t BucketGraph::bin(double resource) const {
        const auto it=std::upper_bound(lower.begin(),lower.end(),resource);
        if(it==lower.begin())throw std::runtime_error("resource precedes bucket range");
        return static_cast<std::size_t>(it-lower.begin()-1);
    }
    namespace {
        // Resource part of eliminateBucketArcs. No bound, dual, source or
        // route data survives a round. Unlike gap fixing this cannot remove
        // a feasible extension, so neither jumps nor restricted proofs arise.
        bool canExtend(const Work& w,const BucketGraph& g,bool backward,
                       int i,int j,double low,double high,double timeGuard) {
            const auto& a=w.data.stage.customers[i-1];
            const auto& c=w.data.stage.customers[j-1];
            const auto& from=backward?c:a;
            const auto& to=backward?a:c;
            const double length=backward?w.arc(j,i):w.arc(i,j);
            double earliest=from.readyTime,latest=to.dueDate;
            if(g.axis==BucketAxis::ServiceStart) {
                if(low>a.dueDate+timeGuard || high+timeGuard<a.readyTime)return false;
                if(backward)latest=std::min(latest,high);
                else earliest=std::max(earliest,low);
            } else {
                // Forward buckets are before paying i. Backward bins are
                // residual Q after the suffix starting at i (including i).
                if(low+a.demand>g.capacity+g.roundingGuard)return false;
                if(backward?c.demand>high+g.roundingGuard:
                    low+a.demand+c.demand>g.capacity+g.roundingGuard)return false;
            }
            return earliest+from.serviceTime+length<=latest+timeGuard;
        }
        // get_topological_order.hpp: preserve iteration order, not just the
        // partial order. LIGHT/HEAVY and addPathByRC are order sensitive.
        // Every start in the group sees the same customer-only supergraph.
        std::vector<std::vector<int>> routeOptOrder(std::vector<std::vector<int>>& edges,const Budget& budget) {
            const auto n=edges.size();
            std::unordered_map<int,std::vector<int>> graph,condensed;
            for(int i=1;i<static_cast<int>(n);++i)graph[i]=std::move(edges[i]);
            std::vector<int> stack,finish,component(n,-1);
            std::vector<bool> visited(n),open(n);
            std::vector<std::vector<int>> transpose(n),parts,order;
            for(const auto& [u,links]:graph) {
                for(int v:links)transpose[v].push_back(u);
                if(visited[u])continue;
                stack.push_back(u);
                while(!stack.empty()) {
                    budget.checkHotLoop();
                    const int i=stack.back();
                    if(!visited[i]) {
                        visited[i]=open[i]=true;
                        for(int j:graph.at(i))if(!visited[j])stack.push_back(j);
                    } else {
                        stack.pop_back();
                        if(open[i]){finish.push_back(i);open[i]=false;}
                    }
                }
            }
            for(auto it=finish.rbegin();it!=finish.rend();++it)if(component[*it]<0) {
                const auto c=static_cast<int>(parts.size());
                auto& part=parts.emplace_back();
                stack.push_back(*it);
                while(!stack.empty()) {
                    budget.checkHotLoop();
                    const int i=stack.back();stack.pop_back();
                    if(component[i]>=0)continue;
                    part.push_back(i);component[i]=c;
                    for(int j:transpose[i])if(component[j]<0)stack.push_back(j);
                }
            }
            if(finish.size()+1!=n)throw std::runtime_error("incomplete bucket DFS");
            std::vector<int> degree(parts.size());
            for(int c=0;c<static_cast<int>(parts.size());++c) {
                budget.check();
                std::unordered_set<int> seen;
                for(int i:parts[c])for(int j:graph.at(i)) {
                    const int v=component[j];
                    if(c!=v && seen.insert(v).second){condensed[c].push_back(v);++degree[v];}
                }
            }
            std::deque<int> ready;
            for(const auto& entry:condensed)if(!degree[entry.first])ready.push_back(entry.first);
            std::vector<bool> emitted(parts.size());
            while(!ready.empty()) {
                const int c=ready.front();ready.pop_front();
                order.push_back(std::move(parts[c]));emitted[c]=true;
                if(auto it=condensed.find(c);it!=condensed.end())
                    for(int v:it->second)if(--degree[v]==0)ready.push_back(v);
            }
            const auto placed=order.size();
            for(std::size_t c=0;c<parts.size();++c)if(!emitted[c]) {
                if(degree[c])throw std::runtime_error("cyclic condensed bucket graph");
                order.push_back(std::move(parts[c]));
            }
            std::sort(order.begin()+placed,order.end(),[](const auto& a,const auto& b){return a.size()>b.size();});
            return order;
        }
        std::vector<std::vector<int>> topologicalComponents(
            const std::vector<std::vector<int>>& graph,const std::vector<std::vector<int>>& transpose,
            const Budget& budget) {
            const int n=static_cast<int>(graph.size())-1;
            std::vector<bool> visited(n+1);
            std::vector<int> finish;
            std::function<void(int)> fillOrder=[&](int u) {
                budget.check();visited[u]=true;
                for(int v:graph[u])if(!visited[v])fillOrder(v);
                finish.push_back(u);
            };
            for(int i=1;i<=n;++i)if(!visited[i])fillOrder(i);
            std::vector<int> membership(n+1,-1);
            std::vector<std::vector<int>> components;
            std::function<void(int,int)> dfsTranspose=[&](int u,int component) {
                budget.check();membership[u]=component;components[component].push_back(u);
                for(int v:transpose[u])if(membership[v]<0)dfsTranspose(v,component);
            };
            for(auto it=finish.rbegin();it!=finish.rend();++it)if(membership[*it]<0) {
                components.emplace_back();dfsTranspose(*it,static_cast<int>(components.size())-1);
            }
            // Keep parallel dependency entries consistently in indegrees and decrements.
            std::vector<std::vector<int>> condensed(components.size());
            std::vector<std::size_t> degree(components.size());
            for(int u=1;u<=n;++u)for(int v:graph[u])if(membership[u]!=membership[v]) {
                budget.check();condensed[membership[u]].push_back(membership[v]);++degree[membership[v]];
            }
            std::deque<int> ready;
            for(int i=0;i<static_cast<int>(components.size());++i)if(degree[i]==0)ready.push_back(i);
            std::vector<std::vector<int>> ordered;
            while(!ready.empty()) {
                budget.check();int c=ready.front();ready.pop_front();
                std::sort(components[c].begin(),components[c].end());ordered.push_back(std::move(components[c]));
                for(int next:condensed[c])if(--degree[next]==0)ready.push_back(next);
            }
            if(ordered.size()!=components.size())throw std::runtime_error("incomplete SCC topological order");
            return ordered;
        }
    }
    BucketGraph buildBucketGraph(Work& w,bool backward,std::size_t usedNodes,std::size_t usedArcs,BucketAxis axis,
                                 BucketOrder order) {
        Timer timer(w.stats.graphBuildSeconds);w.budget.check();
        BucketGraph g;g.customers=w.data.n();g.axis=axis;g.topology=order;
        if(!g.customers)return g;
        const auto& o=w.budget.options;
        if(usedNodes>o.maxGraphNodes || usedArcs>o.maxGraphArcs)
            throw Interrupted{PricingStatus::ResourceLimit,"bidirectional graph budget exceeded"};
        const auto nodeBudget=o.maxGraphNodes-usedNodes,arcBudget=o.maxGraphArcs-usedArcs;
        std::size_t count=w.data.stage.returnDepot.deadline==0 ? 1:o.bucketCount;
        double step=0.;
        if(axis!=BucketAxis::Completion) {
            g.capacity=w.data.stage.originStart.remainingCapacity;
            // StageData checks all R^k <= Q. The index uses Q; the actual
            // extension and each join still use their own remaining capacity.
            const double limit=axis==BucketAxis::Capacity?g.capacity:w.data.stage.returnDepot.deadline;
            if(axis==BucketAxis::ServiceStart) {
                g.service.reserve(g.customers+1);g.service.push_back(0.);
                for(const auto& c:w.data.stage.customers)g.service.push_back(c.serviceTime);
            }
            g.roundingGuard=TOLERANCE+16.*std::numeric_limits<double>::epsilon()*std::max(1.,limit);
            // initializeBucketGraph: scale 100, reserve four possible halvings,
            // and include the upper endpoint. Only bins use this grid, not loads.
            const double units=limit*100.;
            step=std::max(1.,16.*std::floor(units/static_cast<double>(o.bucketCount)/16.));
            const double last=std::floor(units/step);
            if(!std::isfinite(last) || last>=static_cast<double>(nodeBudget/static_cast<std::size_t>(g.customers)))
                throw Interrupted{PricingStatus::ResourceLimit,"resource bucket node budget exceeded"};
            count=static_cast<std::size_t>(last)+1;
        }
        if(count>nodeBudget/static_cast<std::size_t>(g.customers))
            throw Interrupted{PricingStatus::ResourceLimit,"bucket node budget exceeded"};
        const std::size_t nodes=count*g.customers;
        if(nodes && static_cast<std::size_t>(g.customers-1)>arcBudget/nodes)
            throw Interrupted{PricingStatus::ResourceLimit,"bucket arc budget exceeded"};
        g.lower.resize(count);g.buckets.resize(nodes);g.order.resize(count);g.componentRank.resize(count);
        w.stats.bucketNodes+=nodes;
        const double upper=w.data.stage.returnDepot.deadline+TOLERANCE;
        const double timeGuard=2.*TOLERANCE+32.*std::numeric_limits<double>::epsilon()*std::max(1.,upper);
        for(std::size_t b=0;b<count;++b)g.lower[b]=axis!=BucketAxis::Completion?
            step*static_cast<double>(b)/100.:upper*(static_cast<double>(b)/static_cast<double>(count));
        std::size_t entries=0;
        auto reserveEntries=[&](std::size_t amount) {
            if(amount>arcBudget-entries)
                throw Interrupted{PricingStatus::ResourceLimit,"bucket/dependency adjacency budget exceeded"};
            entries+=amount;
        };
        for(std::size_t b=0;b<count;++b) {
            w.budget.check();
            std::vector<std::vector<int>> graph(g.customers+1),transpose(g.customers+1);
            for(int i=1;i<=g.customers;++i)for(int j=1;j<=g.customers;++j) {
                w.budget.check();if(i==j)continue;
                // Initial order uses the full supergraph. On rebuild mirror
                // getTopologicalOrder4OneBin: only actual successors can push.
                if(axis==BucketAxis::Completion || canExtend(w,g,backward,i,j,g.lower[b],
                        b+1<count?g.lower[b+1]:(axis==BucketAxis::Capacity?g.capacity:upper),timeGuard)) {
                    reserveEntries(1);g.at(i,b).bucketArcs.push_back(j);++w.stats.bucketArcs;++g.successorEntries;
                } else if(order==BucketOrder::RetainedArcs)continue;
                const auto& c=w.data.stage.customers[j-1];
                if(axis!=BucketAxis::Completion) {
                    // Any same-bin propagation consumes at most the bin width.
                    // Include equality, zero demands and the tolerance at Q.
                    const auto& from=backward?c:w.data.stage.customers[i-1];
                    const double delta=axis==BucketAxis::Capacity?from.demand:
                        from.serviceTime+(backward?w.arc(j,i):w.arc(i,j));
                    const bool inWindow=axis==BucketAxis::Capacity || (backward?
                        c.dueDate>=g.lower[b]-g.roundingGuard:
                        c.readyTime<=g.lower[b]+step/100.+g.roundingGuard);
                    if(inWindow && delta<=step/100.+g.roundingGuard) {
                        reserveEntries(2);graph[i].push_back(j);
                        if(order==BucketOrder::CapturedV3)transpose[j].push_back(i);
                        w.stats.dependencyArcs+=2;g.dependencyEntries+=2;
                    }
                    continue;
                }
                const double binUpper=b+1<count?g.lower[b+1]:upper;
                const double next=backward
                    ? std::min(c.dueDate+TOLERANCE+c.serviceTime,binUpper-w.data.stage.customers[i-1].serviceTime-w.arc(j,i))
                    : std::max(g.lower[b]+w.arc(i,j),c.readyTime)+c.serviceTime;
                if(!std::isfinite(next))throw std::runtime_error("nonfinite optimistic bucket propagation");
                // Reverse optimistic propagation uses a supremum (upper boundary).
                // It may land exactly in bin b+1 while real zero-resource moves
                // remain inside b. Retain that dependency too, never omit an SCC edge.
                if(next>=0 && next<=upper && (!backward || next>=c.readyTime+c.serviceTime)
                    && (backward?next>=g.lower[b]:g.bin(next)==b)) {
                    // Lower-bound propagation is monotone: all actual same-bin extensions
                    // are represented. Extra edges only make SCCs bigger, never lose routes.
                    reserveEntries(2);graph[i].push_back(j);transpose[j].push_back(i);
                    w.stats.dependencyArcs+=2;g.dependencyEntries+=2;
                }
            }
            g.order[b]=axis==BucketAxis::Completion || order==BucketOrder::CapturedV3?
                topologicalComponents(graph,transpose,w.budget):routeOptOrder(graph,w.budget);
            g.componentRank[b].assign(g.customers+1,-1);
            for(int k=0;k<static_cast<int>(g.order[b].size());++k)
                for(int i:g.order[b][k])g.componentRank[b][i]=k;
        }
        g.adjacencyEntries=entries;
        return g;
    }
}
