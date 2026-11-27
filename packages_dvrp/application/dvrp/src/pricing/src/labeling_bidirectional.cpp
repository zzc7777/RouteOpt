/* RouteOpt GPL-3.0. DVRP multi-start bidirectional orchestration and edge joins.
 * Unlike a negative-columns-only search, preserve the minimum even when >= 0.
 * Node-memory Rank-1 join carries follow Pecin et al. (2017), section 4.1.2. */
#include "bidirectional_internal.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

namespace RouteOpt::Application::DVRP::PricingDetail {
    namespace {
        struct RuleKey {
            routeOptLong banned;
            std::vector<int> next,previous;
            std::vector<std::pair<int,int>> forbidden;
            std::vector<std::vector<int>> neighbors;
            std::vector<double> arcDuals;
            bool operator==(const RuleKey&) const = default;
            explicit RuleKey(const Work& w):banned(w.bannedCustomers),next(w.forcedNext),previous(w.forcedPrevious),
                forbidden(w.forbiddenArcs),neighbors(w.requiredNeighbors),arcDuals(w.branchContributions) {}
        };
        struct Group {RuleKey key;std::vector<std::size_t> starts;double capacity{};};
        struct Joined {std::size_t forward{NO_LABEL},backward{NO_LABEL};double cost{},rc{INF};};
        bool less(const Joined& a,const Joined& b) {
            return std::tie(a.rc,a.forward,a.backward)<std::tie(b.rc,b.forward,b.backward);
        }
        double checked(double v) {
            if(!std::isfinite(v))throw std::runtime_error("nonfinite bidirectional join arithmetic");return v;
        }
        struct JoinCollector {
            Work& w;const BackwardSearch& b;
            Joined best;std::vector<Joined> negative;
            void add(Joined q) {
                if(less(q,best))best=q;
                if(q.rc>=RC_TOLERANCE)return;
                if(std::any_of(negative.begin(),negative.end(),[&](const auto& r){return r.forward==q.forward&&r.backward==q.backward;}))return;
                if(negative.size()<w.budget.options.maxNegativeRoutesPerStart)negative.push_back(q);
                else {auto worst=std::max_element(negative.begin(),negative.end(),less);if(less(q,*worst))*worst=q;}
            }
            double cutoff() const {
                double batch=RC_TOLERANCE;
                if(negative.size()==w.budget.options.maxNegativeRoutesPerStart)
                    batch=std::max_element(negative.begin(),negative.end(),less)->rc;
                return std::max(best.rc,batch);
            }
            PricedRoute recover(const Joined& q) const {
                if(q.backward==NO_LABEL)return w.recover(q.forward,q.cost,q.rc);
                StageRoute route;route.startKey=w.start.startKey;
                for(auto id=q.forward;w.labels.at(id).vertex!=0;id=w.labels.at(id).predecessor) {
                    w.budget.check();route.customerSequence.push_back(w.data.stage.customers[w.labels[id].vertex-1].id);
                }
                std::reverse(route.customerSequence.begin(),route.customerSequence.end());
                for(auto id=q.backward;b.labels.at(id).vertex!=w.data.n()+1;id=b.labels.at(id).predecessor) {
                    w.budget.check();route.customerSequence.push_back(w.data.stage.customers[b.labels[id].vertex-1].id);
                }
                return w.validateSequence(std::move(route),q.cost,q.rc);
            }
            void join(const BucketGraph* graph) {
                Timer timer(w.stats.joinSeconds),search(w.stats.searchSeconds);
                // Gather only undominated labels; sorted bounds are round-local.
                const auto bins=graph?graph->lower.size():std::size_t(1);
                std::vector<std::vector<std::size_t>> byBin(std::size_t(w.data.n())*bins);
                for(std::size_t id=1;id<b.labels.size();++id)if(b.labels[id].active) {
                    w.budget.check();const auto& l=b.labels[id];
                    byBin[(graph?graph->bin(l.time):0)*w.data.n()+l.vertex-1].push_back(id);
                }
                for(auto& ids:byBin)std::sort(ids.begin(),ids.end(),[&](auto a,auto c){
                    w.budget.check();return b.labels[a].rc==b.labels[c].rc?a<c:b.labels[a].rc<b.labels[c].rc;});
                for(std::size_t f=0;f<w.labels.size();++f)if(w.labels[f].active) {
                    const auto& front=w.labels[f];
                    for(int j=1;j<=w.data.n();++j) {
                        w.budget.check();
                        if((front.pendingNext!=-1 && front.pendingNext!=j) || !w.arcAllowed(front.vertex,j))continue;
                        const auto& customer=w.data.stage.customers[j-1];
                        const double distance=w.arc(front.vertex,j);
                        const double earliest=checked(std::max(checked(front.time+distance),customer.readyTime)+customer.serviceTime);
                        if(earliest>w.data.stage.returnDepot.deadline+TOLERANCE)continue;
                        const double bridge=checked(w.weight*distance-w.branchDual(front.vertex,j)-w.cutDual(front.vertex,j));
                        const auto first=graph?graph->bin(earliest):0;
                        for(std::size_t bin=bins;bin>first;) {
                            --bin;
                            for(auto id:byBin[bin*w.data.n()+j-1]) {
                                w.budget.checkDominance();++w.stats.joinChecks;const auto& back=b.labels[id];
                                const double lower=checked(front.rc+bridge+back.rc);
                                // Carries are nonnegative. Keep positive minima, not just negative columns.
                                if(lower>cutoff()){++w.stats.boundSkips;break;}
                                if(earliest>back.time || front.load+back.load>w.start.remainingCapacity+TOLERANCE
                                    || (back.pendingNext!=-1 && back.pendingNext!=front.vertex)
                                    || (front.visited & back.visited).any()
                                    || (w.data.ng && front.visits+back.visits>std::size_t(w.data.n())))continue;
                                double rc=lower;
                                for(std::size_t c=0;c<w.lmPenalties.size();++c)
                                    if(int(w.residue(front,c))+int(b.residue(back,c))>=w.lmDenominators[c])
                                        rc=checked(rc+w.lmPenalties[c]);
                                ++w.stats.feasibleJoins;
                                add({f,id,checked(front.cost+distance+back.cost),rc});
                            }
                        }
                    }
                }
            }
            StartPricingResult result(std::vector<PricedRoute>& candidates) const {
                StartPricingResult r;r.startKey=w.start.startKey;
                if(best.forward==NO_LABEL)return r;
                r.hasFeasibleRoute=true;r.bestRoute=recover(best);r.minimumReducedCost=r.bestRoute->reducedCost;
                if(*r.minimumReducedCost>=RC_TOLERANCE)return r;
                candidates.push_back(*r.bestRoute);std::set<std::vector<int>> seen{r.bestRoute->route.customerSequence};
                auto pending=negative;std::sort(pending.begin(),pending.end(),less);
                for(const auto& q:pending) {
                    if(candidates.size()>=w.budget.options.maxNegativeRoutesPerStart)break;
                    auto witness=recover(q);
                    if(seen.insert(witness.route.customerSequence).second)candidates.push_back(std::move(witness));
                }
                std::sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& c){
                    return std::tie(a.reducedCost,a.route.customerSequence)<std::tie(c.reducedCost,c.route.customerSequence);});
                return r;
            }
        };
    }
    void runBidirectional(const PreparedStage& data,const RmpDuals& duals,const RoundCosts& costs,
        const Budget& budget,PricingResult& result,SearchWorkspace& forwardMemory,BidirectionalWorkspace& memory,
        const BucketGraph* forwardGraph,const BucketGraph* backwardGraph,double meeting) {
        std::vector<const StartSpec*> starts{&data.stage.originStart};
        for(const auto& start:data.stage.externalStarts)starts.push_back(&start);
        std::vector<Group> groups;
        for(std::size_t i=0;i<starts.size();++i) {
            budget.check();PricingStatistics ignored;
            Work compiled(data,*starts[i],duals,budget,ignored,nullptr,&costs,false);
            RuleKey key(compiled);
            auto group=groups.end();
            if(budget.options.shareBackwardLabels)
                group=std::find_if(groups.begin(),groups.end(),[&](const auto& g){return g.key==key;});
            if(group==groups.end())groups.push_back({std::move(key),{i},starts[i]->remainingCapacity});
            else {group->starts.push_back(i);group->capacity=std::max(group->capacity,starts[i]->remainingCapacity);}
        }
        std::vector<StartPricingResult> answers(starts.size());
        std::vector<std::vector<PricedRoute>> candidates(starts.size());
        for(const auto& group:groups) {
            forwardMemory.labels.clear();forwardMemory.lmStates.clear();
            budget.check();Work rules(data,*starts[group.starts.front()],duals,budget,result.statistics,nullptr,&costs,false);
            BackwardSearch backward(rules,memory.backward,group.capacity,meeting);
            ++result.statistics.backwardGroups;result.statistics.backwardReuseStarts+=group.starts.size()-1;
            backward.run(backwardGraph);
            for(auto at:group.starts) {
                budget.check();Work w(data,*starts[at],duals,budget,result.statistics,&forwardMemory,&costs);
                w.forwardLimit=meeting;w.otherRetainedLabels=backward.labels.size();
                result.statistics.peakRetainedLabels=std::max(result.statistics.peakRetainedLabels,w.labels.size()+w.otherRetainedLabels);
                {Timer timer(result.statistics.forwardSeconds);
                 if(forwardGraph)runBucket(w,*forwardGraph);else runPlain(w);}
                result.statistics.forwardLabels+=w.labels.size();
                JoinCollector collected{w,backward};
                if(w.bestLabel!=NO_LABEL)collected.add({w.bestLabel,NO_LABEL,w.bestCost,w.bestRc});
                for(const auto& q:w.negativeLabels)collected.add({q.id,NO_LABEL,q.cost,q.rc});
                collected.join(backwardGraph);
                answers[at]=collected.result(candidates[at]);
            }
            // Release logical records before the next group; vector capacity is reused.
            memory.backward.labels.clear();memory.backward.lmStates.clear();
        }
        result.starts=std::move(answers);
        for(auto& batch:candidates)for(auto& candidate:batch)result.candidates.push_back(std::move(candidate));
    }
}
