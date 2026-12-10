/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Resource propagation, exact dominance and predecessor recovery adapted from
 * pricing_functors.hpp, dominance.hpp, write_columns_from_pricing.hpp.
 * DVRP: start-specific resources, independent sink, optional ng/RCC/lm-SRC, stable indices.
 * Stage validation mirrors the independent production RMP boundary. */
#include "pricing_internal.hpp"
#include "safe_arc_filter.hpp"
#include "cut_controller.hpp"
#include "rcc_controller.hpp"
#include "lm_src_controller.hpp"
#include <iterator>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <tuple>

namespace RouteOpt::Application::DVRP::PricingDetail {
    namespace {
        void require(bool ok,const std::string& why) {
            if(!ok)throw std::invalid_argument("DVRP pricing: "+why);
        }
        void finite(double v,const char* name) { require(std::isfinite(v),std::string(name)+" must be finite"); }
        void location(Location p) { finite(p.x,"x");finite(p.y,"y"); }
        double checked(double v) {
            if(!std::isfinite(v))throw std::runtime_error("DVRP pricing: nonfinite arithmetic");
            return v;
        }
        bool near(double a,double b) {
            return std::isfinite(a)&&std::isfinite(b)&&std::abs(a-b)<=1e-8*std::max({1.,std::abs(a),std::abs(b)});
        }
    }
    void Budget::check() const {
        if(std::chrono::duration<double>(Clock::now()-began).count()>=options.timeLimitSeconds)
            throw Interrupted{PricingStatus::TimeLimit,"pricing time limit (all starts)"};
    }
    void Budget::checkSearch() const {
        const double elapsed=std::chrono::duration<double>(Clock::now()-began).count();
        if(elapsed>=options.timeLimitSeconds)
            throw Interrupted{PricingStatus::TimeLimit,"pricing time limit (all starts)"};
        if(options.level!=PricingLevel::Exact && elapsed>=std::min(options.heuristicTimeLimitSeconds,softDeadlineSeconds))
            throw HeuristicQuotaReached{};
    }
    void Budget::checkDominance() const {
        // Bounded sampling only inside comparisons; all search/recovery boundaries
        // and the final certificate still check immediately.
        if(comparisonsUntilCheck==0){checkSearch();comparisonsUntilCheck=64;}
        --comparisonsUntilCheck;
    }
    bool resourceCertifiesVisitLimit(const PreparedStage& p,double maxCapacity,double earliestStart,const Budget& budget,bool relaxCapacity) {
        if(!budget.options.resourceCertifiedVisitDominance || budget.options.level!=PricingLevel::Exact || !p.ng || p.n()==0)
            return false;
        budget.check();
        const auto n=std::size_t(p.n());
        const double deadline=p.stage.returnDepot.deadline;
        if(!std::isfinite(maxCapacity) || !std::isfinite(earliestStart) || !std::isfinite(deadline))return false;
        double minDemand=INF,minService=INF;
        for(const auto& c:p.stage.customers) {
            budget.check();
            if(!std::isfinite(c.demand) || !std::isfinite(c.serviceTime) || c.demand<0 || c.serviceTime<0)return false;
            minDemand=std::min(minDemand,c.demand);minService=std::min(minService,c.serviceTime);
        }
        if(minDemand<=0 && minService<=0)return false;
        const auto down=[](double x){return std::nextafter(x,-INF);};
        const auto up=[](double x){return std::nextafter(x,INF);};
        const double capacityUpper=up(maxCapacity+TOLERANCE);
        std::vector<double> load(n+2),forward(n+2),backward(n+2);
        forward[0]=earliestStart;backward[1]=up(deadline+TOLERANCE);
        if(!std::isfinite(capacityUpper) || !std::isfinite(backward[1]))return false;
        for(std::size_t i=1;i<=n+1;++i) {
            budget.check();
            load[i]=down(load[i-1]+minDemand);
            forward[i]=down(forward[i-1]+minService);
            if(i>1)backward[i]=up(backward[i-1]-minService);
            if(!std::isfinite(load[i]) || !std::isfinite(forward[i]) || !std::isfinite(backward[i]))return false;
        }
        bool capacityCertificate=!relaxCapacity && minDemand>0,timeCertificate=minService>0;
        auto exclude=[&](std::size_t prefix,std::size_t suffix) {
            const double loadLower=down(load[prefix]+load[suffix]);
            if(!std::isfinite(loadLower))return false;
            capacityCertificate=capacityCertificate && loadLower>capacityUpper;
            // back.time is the first suffix customer's COMPLETION upper bound.
            // The bridge counts that customer's service once, hence prefix+1.
            timeCertificate=timeCertificate && forward[prefix+1]>backward[suffix];
            return capacityCertificate || timeCertificate;
        };
        // Cover every forward/backward accumulation order, not just the real-
        // arithmetic product (n+1)*minResource. Strict inequalities are needed.
        for(std::size_t prefix=0;prefix<=n;++prefix) {
            budget.check();
            for(std::size_t suffix=1;suffix<=n;++suffix)
                if(prefix+suffix>n && !exclude(prefix,suffix))return false;
        }
        // A backward replacement can hit its own extension guard before join.
        // The forward n+1 endpoint alone does not certify this rounding order.
        return exclude(0,n+1);
    }
    RoundCosts::RoundCosts(const PreparedStage& p,const RmpDuals& d,const Budget& b):stride(p.n()+2) {
        customers.resize(p.n()+1);
        for(int j=1;j<=p.n();++j){b.check();customers[j]=d.customers.at(p.stage.customers[j-1].id);}
        bool hasRcc=false;
        if(p.cuts)for(const auto& c:p.cuts->definitions)if(c.family==Cuts::CutFamily::Rcc)hasRcc=true;
        if(!hasRcc)return;
        rcc.assign(std::size_t(stride)*stride,0.);
        // Preserve the old per-arc definition order, including tiny nonzero duals.
        for(int from=1;from<=p.n();++from)for(int to=1;to<=p.n();++to) {
            b.check();double sum=0;
            for(const auto& c:p.cuts->definitions)
                if(c.family==Cuts::CutFamily::Rcc && RCCs::internalConnection(c,from,to))sum+=d.cutDuals.at(c.id);
            // Nonfinite arithmetic is rejected on USE, as before; unreachable arcs
            // must not introduce a new failure merely because they were prepared.
            rcc[std::size_t(from)*stride+to]=sum;
        }
    }
    Work::Work(const PreparedStage& p,const StartSpec& k,const RmpDuals& d,const Budget& b,PricingStatistics& st,
               SearchWorkspace* memory,const RoundCosts* preparedCosts,bool seedSource)
        :data(p),start(k),duals(d),budget(b),stats(st),weight(d.phase==RmpPhase::Cost?1.:0.),
         sourceDistances(p.shared->sourceDistances.at(k.startKey)),
         ownedCosts(preparedCosts?std::nullopt:std::optional<RoundCosts>{std::in_place,p,d,b}),
         costs(preparedCosts?*preparedCosts:*ownedCosts),
         workspace(memory?*memory:ownedWorkspace),labels(workspace.labels) {
        labels.clear();
        workspace.lmStates.clear(); // No residue or dual survives a pricing call/start.
        lmVisits.resize(data.n()+1);
        if(data.cuts)for(const auto& c:data.cuts->definitions) {
            budget.check();
            if(c.family!=Cuts::CutFamily::LmSrc || duals.cutDuals.at(c.id)==0.)continue;
            const auto slot=lmPenalties.size();
            lmPenalties.push_back(-duals.cutDuals.at(c.id));
            lmDenominators.push_back(c.denominator);
            lmArcDefinitions.push_back(c.memoryMode==Cuts::LmMemoryMode::Arc?&c:nullptr);
            if(c.memoryMode==Cuts::LmMemoryMode::Node) {
                for(int j:c.memory) {
                    budget.check();
                    lmVisits.at(j).push_back({slot,Rank1Cuts::multiplier(c,j)});
                }
            } else {
                if(lmArcVisits.empty())lmArcVisits.resize(data.n()+1);
                // A base customer seeds its multiplier even without an incoming
                // memory edge. Non-base endpoints can carry a prior residue.
                std::vector<bool> touched(data.n()+1,false);
                auto addVisit=[&](int j) {
                    budget.check();if(touched.at(j))return;touched[j]=true;
                    lmArcVisits.at(j).push_back({slot,Rank1Cuts::multiplier(c,j)});
                };
                for(int j:c.customers)addVisit(j);
                for(const auto& [from,to]:c.arcMemory){addVisit(from);addVisit(to);}
            }
        }
        forcedNext.assign(data.n()+2,-1); forcedPrevious.assign(data.n()+2,-1);
        requiredNeighbors.resize(data.n()+2);
        auto rfIndex=[&](RfElement e) {
            if(e.kind==RfElementKind::ExternalStart)return e.key==start.startKey?-1:-2;
            const int i=data.index.at(e.key);rfMask.set(i);return i;
        };
        auto endpoint=[&](ArcEndpoint e) {
            return e.kind==ArcEndpointKind::Source?0:e.kind==ArcEndpointKind::Return?data.n()+1:data.index.at(e.customerId);
        };
        auto force=[](int& slot,int value) { if(slot==-1)slot=value;else if(slot!=value)slot=-2; };
        for(const auto& decision:data.context.decisions) {
            budget.check();
            if(const auto* rf=std::get_if<RfDecision>(&decision)) {
                rfRules.push_back({rfIndex(rf->first),rfIndex(rf->second),rf->together});
                continue;
            }
            const auto& rule=std::get<ArcDecision>(decision);
            const int from=endpoint(rule.arc.from),to=endpoint(rule.arc.to);
            const bool own=rule.arc.startKey==-1 || rule.arc.startKey==start.startKey;
            const bool undirected=isUndirectedStrategy(data.context.strategy)
                && from>0 && to<=data.n();
            if(!rule.use) { if(own) {
                forbiddenArcs.emplace_back(from,to);
                if(undirected)forbiddenArcs.emplace_back(to,from);
            }continue; }
            if(data.ng)continue; // ng 1-side constraints live in the RMP, not forced adjacency.
            if(!own) {
                if(from>0 && from<=data.n())bannedCustomers.set(from);
                if(to>0 && to<=data.n())bannedCustomers.set(to);
            } else if(from==0 && to==data.n()+1) {
                for(int j=1;j<=data.n();++j)bannedCustomers.set(j);
            } else if(undirected) {
                requiredNeighbors[from].push_back(to);requiredNeighbors[to].push_back(from);
            } else {
                // Source may launch OTHER routes too; only force customer endpoints.
                if(from>0)force(forcedNext[from],to);
                if(to<=data.n())force(forcedPrevious[to],from);
            }
        }
        for(auto& neighbors:requiredNeighbors) {
            std::sort(neighbors.begin(),neighbors.end());
            neighbors.erase(std::unique(neighbors.begin(),neighbors.end()),neighbors.end());
        }
        hasRfMemory=rfMask.any();
        if(data.ng && !duals.branches.empty()) {
            const auto stride=costs.stride;
            branchContributions.assign(std::size_t(stride)*stride,0.);
            auto ep=[&](int i){return i==0?ArcEndpoint{ArcEndpointKind::Source,0}:
                i==data.n()+1?ArcEndpoint{ArcEndpointKind::Return,0}:
                ArcEndpoint{ArcEndpointKind::Customer,data.stage.customers[i-1].id};};
            for(int from=0;from<=data.n();++from)for(int to=1;to<=data.n()+1;++to) {
                budget.check();
                const auto it=duals.branches.find(projectArc(start.startKey,ep(from),ep(to),data.context.strategy));
                if(it!=duals.branches.end())branchContributions[std::size_t(from)*stride+to]=it->second;
            }
        }
        Label source;source.time=k.startTime;
        source.rc=k.kind==StartKind::External ? -d.externalStarts.at(k.startKey):0;
        if(seedSource) {
            visitLimitCertified=resourceCertifiesVisitLimit(data,k.remainingCapacity,k.startTime,budget,d.relaxCapacity);
            if(visitLimitCertified)++stats.certifiedVisitStarts;
            retain(source);
        }
    }
    double Work::arc(int from,int to) const {
        return from==0?sourceDistances.at(to):data.distances.at(from).at(to);
    }
    double Work::branchDual(int from,int to) const {
        return branchContributions.empty()?0:branchContributions[std::size_t(from)*costs.stride+to];
    }
    double Work::cutDual(int from,int to) const {
        return costs.rcc.empty()?0:checked(costs.rcc[std::size_t(from)*costs.stride+to]);
    }
    bool Work::lmArcRetains(std::size_t cut,int from,int to) const {
        const auto* definition=lmArcDefinitions.at(cut);
        if(!definition)return true; // Node-mode joins keep the existing residue rule.
        if(from<1 || to<1 || from>data.n() || to>data.n())return false;
        if(from>to)std::swap(from,to);
        return std::binary_search(definition->arcMemory.begin(),definition->arcMemory.end(),std::pair{from,to});
    }
    bool Work::rfAllowed(const routeOptLong& visited,bool finishing) const {
        auto seen=[&](int i){return i==-1 || (i>=0 && visited.test(i));};
        for(const auto& r:rfRules) {
            const bool a=seen(r.first),b=seen(r.second);
            if(r.together ? finishing && a!=b : a&&b)return false;
        }
        return true;
    }
    bool Work::arcAllowed(int from,int to) const {
        if(to<=data.n() && bannedCustomers.test(to))return false;
        if(forcedNext[from]!=-1 && forcedNext[from]!=to)return false;
        if(forcedPrevious[to]!=-1 && forcedPrevious[to]!=from)return false;
        return std::find(forbiddenArcs.begin(),forbiddenArcs.end(),std::pair{from,to})==forbiddenArcs.end();
    }
    std::optional<double> Work::filteredDeparture(int from,int to,double time) {
        if(!safeFilter || from==0 || to==data.n()+1)return time;
        const auto departure=safeFilter->departure(from,to,time,*filterGraph,budget.options.safeArcs.jumpArcs);
        if(departure && *departure>time)++stats.safeArcJumps;
        return departure;
    }
    std::optional<Label> Work::extend(std::size_t parent,int j) {
        budget.checkSearch();
        const auto& previous=labels.at(parent);
        // A capacity crossing label remains a complete prefix for return/join.
        // Cutting the NEW load instead would miss demand > half-capacity routes.
        if(previous.load>capacityFrontier){++stats.capacityFrontierStops;return {};}
        if(previous.visited.test(j) || (data.ng && previous.visits>=static_cast<std::size_t>(data.n())))return {};
        if(previous.pendingNext!=-1 && previous.pendingNext!=j)return {};
        if(!arcAllowed(previous.vertex,j))return {};
        const auto departure=filteredDeparture(previous.vertex,j,previous.time);
        if(!departure)return {};
        int pending=-1;
        for(int neighbor:requiredNeighbors[j])if(neighbor!=previous.vertex) {
            if(pending!=-1 || previous.visited.test(neighbor))return {};
            pending=neighbor;
        }
        auto visited=previous.visited;
        if(data.ng)visited &= data.ng->neighborhoods.at(j);
        visited.set(j);
        if(!rfAllowed(visited,false))return {};
        const auto& c=data.stage.customers.at(j-1);
        const double length=arc(previous.vertex,j);
        const double load=checked(previous.load+c.demand);
        const double begin=std::max(checked(*departure+length),c.readyTime);
        const double time=checked(begin+c.serviceTime);
        if((!duals.relaxCapacity && load>start.remainingCapacity+TOLERANCE) || begin>c.dueDate+TOLERANCE
            || time>data.stage.returnDepot.deadline+TOLERANCE)return {};
        if(time>forwardLimit) {
            if(budget.options.frontierJoins) {
                frontier.push_back({parent,j});++stats.frontierConnections;
            }
            return {};
        }
        Label next;next.visits=previous.visits+1;next.vertex=j;next.pendingNext=pending;next.time=time;next.load=load;
        next.cost=checked(previous.cost+length);
        next.rc=checked(checked(previous.rc+weight*length)-customerDual(j)-branchDual(previous.vertex,j));
        if(data.cuts)next.rc=checked(next.rc-cutDual(previous.vertex,j));
        if(!lmPenalties.empty()) {
            const auto width=lmPenalties.size(),row=labels.size();
            if(row>=workspace.lmStates.max_size()/width)
                throw Interrupted{PricingStatus::ResourceLimit,"lm residue storage limit"};
            workspace.lmStates.resize((row+1)*width);
            auto first=workspace.lmStates.begin()+row*width;
            std::fill(first,first+width,0); // Leaving M resets residue, not accumulated rc.
            for(const auto& visit:lmVisits.at(j)) {
                const auto old=residue(previous,visit.cut);
                const int sum=int(old)+visit.multiplier,denominator=lmDenominators[visit.cut];
                const bool carry=sum>=denominator; // Each default numerator is < denominator.
                first[visit.cut]=static_cast<unsigned char>(sum-(carry?denominator:0));
                if(carry)next.rc=checked(next.rc+lmPenalties[visit.cut]);
            }
            if(!lmArcVisits.empty())for(const auto& visit:lmArcVisits.at(j)) {
                // Reset BEFORE adding the target multiplier. In particular,
                // a C-to-C connection is not implicitly a memory edge.
                const int old=lmArcRetains(visit.cut,previous.vertex,j)?int(residue(previous,visit.cut)):0;
                const int sum=old+visit.multiplier,denominator=lmDenominators[visit.cut];
                const bool carry=sum>=denominator;
                first[visit.cut]=static_cast<unsigned char>(sum-(carry?denominator:0));
                if(carry)next.rc=checked(next.rc+lmPenalties[visit.cut]);
            }
            next.lmState=row; // insert() consumes the trial row before the next extension.
        }
        next.visited=visited;next.predecessor=parent;
        return next;
    }
    unsigned char Work::residue(const Label& l,std::size_t cut) const {
        return l.lmState==NO_LABEL?0:workspace.lmStates.at(l.lmState*lmPenalties.size()+cut);
    }
    bool Work::dominates(const Label& a,const Label& b) {
        budget.checkDominance();++stats.dominanceChecks;
        if(a.pendingNext!=b.pendingNext)return false;
        // With a time-dependent mask and no jumps, even labels in the SAME
        // current bin can reach different future bins. Earlier does not imply
        // the ability to simulate the later suffix; compare identical times only.
        if(safeFilter && !budget.options.safeArcs.jumpArcs && a.time!=b.time)return false;
        // Preserve the baseline's cheap resource tests BEFORE bitset operations.
        if(budget.options.level==PricingLevel::Exact) {
            if(!(a.vertex==b.vertex && a.time<=b.time && (duals.relaxCapacity || a.load<=b.load) && a.rc<=b.rc))return false;
            if(data.ng) {
                if(visitLimitCertified)++stats.visitComparisonsSkipped;
                else if(a.visits>b.visits)return false;
            }
            if((a.visited & ~b.visited).any()
                || (hasRfMemory && (a.visited & rfMask)!=(b.visited & rfMask)))return false;
            double compensated=a.rc;
            for(std::size_t c=0;c<lmPenalties.size();++c) {
                if(residue(a,c)>residue(b,c))compensated=checked(compensated+lmPenalties[c]);
                if(compensated>b.rc)return false;
            }
            if(visitLimitCertified && a.visits>b.visits)++stats.forwardReverseVisitDominations;
            return true;
        }
        // RouteOpt dominance.hpp: LIGHT omits resources/memory, HEAVY omits memory.
        // RF obligations stay identical at ALL levels; expansion validates the selected elementary/ng domain.
        if(a.vertex!=b.vertex || a.rc>b.rc)return false;
        if(budget.options.level==PricingLevel::Heavy && (a.time>b.time || (!duals.relaxCapacity && a.load>b.load)))return false;
        return !hasRfMemory || (a.visited & rfMask)==(b.visited & rfMask);
    }
    std::size_t Work::retain(Label l) {
        budget.checkSearch();
        if(otherRetainedLabels>=budget.options.maxLabels || labels.size()>=budget.options.maxLabels-otherRetainedLabels)
            throw Interrupted{PricingStatus::ResourceLimit,"retained label budget exceeded"};
        if(budget.options.level!=PricingLevel::Exact) {
            const auto limit=budget.heuristicLabelLimit();
            if(otherRetainedLabels>=limit || labels.size()>=limit-otherRetainedLabels)throw HeuristicQuotaReached{};
        }
        const auto id=labels.size();
        if(!lmPenalties.empty() && l.lmState==NO_LABEL) {
            if(id>=workspace.lmStates.max_size()/lmPenalties.size())
                throw Interrupted{PricingStatus::ResourceLimit,"lm residue storage limit"};
            workspace.lmStates.resize((id+1)*lmPenalties.size(),0);
            l.lmState=id;
        }
        labels.push_back(std::move(l));++stats.generatedLabels;
        stats.peakRetainedLabels=std::max(stats.peakRetainedLabels,labels.size()+otherRetainedLabels);
        return id;
    }
    std::optional<std::size_t> Work::insert(std::vector<std::size_t>& list,Label next) {
        for(auto id:list)if(labels[id].active && dominates(labels[id],next))return {};
        if(budget.options.level!=PricingLevel::Exact) {
            // A soft stop must leave the old partial search usable. Neither a
            // dominance scan nor retain() may invalidate old records before the
            // replacement has been committed successfully.
            std::vector<std::size_t> replaced;
            for(auto id:list)if(labels[id].active && dominates(next,labels[id]))replaced.push_back(id);
            const auto id=retain(std::move(next));
            for(auto old:replaced)labels[old].active=false;
            list.erase(std::remove_if(list.begin(),list.end(),[&](auto old){return !labels[old].active;}),list.end());
            list.push_back(id);return id;
        }
        // Do not destroy predecessors: descendants and the best route use stable IDs.
        for(auto id:list)if(labels[id].active && dominates(next,labels[id]))labels[id].active=false;
        list.erase(std::remove_if(list.begin(),list.end(),[&](auto id){return !labels[id].active;}),list.end());
        const auto id=retain(std::move(next));list.push_back(id);return id;
    }
    void Work::complete(std::size_t id) {
        budget.checkSearch();
        const auto& l=labels.at(id);
        if(l.vertex==0 && start.kind==StartKind::Origin)return;
        if(l.pendingNext!=-1)return;
        if(!rfAllowed(l.visited,true) || !arcAllowed(l.vertex,data.n()+1))return;
        const double length=arc(l.vertex,data.n()+1);
        if(checked(l.time+length)>data.stage.returnDepot.deadline+TOLERANCE)return;
        const double rc=checked(l.rc+weight*length-branchDual(l.vertex,data.n()+1)),cost=checked(l.cost+length);
        if(rc<bestRc) { bestRc=rc;bestCost=cost;bestLabel=id; }
        if(rc<RC_TOLERANCE && budget.options.maxNegativeRoutesPerStart>1) {
            const auto less=[](const FinishedLabel& a,const FinishedLabel& b) {
                return a.rc<b.rc || (a.rc==b.rc && a.id<b.id);
            };
            FinishedLabel next{id,cost,rc};
            if(budget.options.routeoptSupply) {
                if(rc<negativeThreshold) {
                    negativeLabels.push_back(next);++stats.candidateTupleUpdates;
                    if(negativeLabels.size()>=budget.options.maxNegativeRoutesPerStart)
                        negativeThreshold=negativeLabels[negativeLabels.size()-budget.options.maxNegativeRoutesPerStart].rc;
                }
            }
            else if(negativeLabels.size()<budget.options.maxNegativeRoutesPerStart)negativeLabels.push_back(next);
            else {auto worst=std::max_element(negativeLabels.begin(),negativeLabels.end(),less);
                  if(less(next,*worst))*worst=next;}
        }
        // Each retained prefix is completed once, so these are distinct ordered
        // routes, not partial labels. Keep the best/candidate records above before
        // returning control to the RMP. Exact pricing ignores this option entirely.
        if(rc<RC_TOLERANCE && budget.options.level!=PricingLevel::Exact && budget.options.heuristicEarlySupply
            && ++completedNegativeRoutes>=budget.options.maxNegativeRoutesPerStart)
            throw HeuristicBatchReady{};
    }
    PricedRoute Work::recover(std::size_t terminal,double expectedCost,double expectedRc) const {
        PricedRoute witness;witness.route.startKey=start.startKey;
        for(auto id=terminal;labels.at(id).vertex!=0;id=labels.at(id).predecessor) {
            budget.check();
            witness.route.customerSequence.push_back(data.stage.customers.at(labels[id].vertex-1).id);
        }
        std::reverse(witness.route.customerSequence.begin(),witness.route.customerSequence.end());
        return validateSequence(std::move(witness.route),expectedCost,expectedRc);
    }
    PricedRoute Work::validateSequence(StageRoute route,double expectedCost,double expectedRc) const {
        PricedRoute witness;witness.route=std::move(route);
        require(witness.route.startKey==start.startKey,"recovered route belongs to another start");
        require(start.kind==StartKind::External || !witness.route.customerSequence.empty(),"empty origin route");
        require(data.ng?ngRouteAllowed(witness.route,*data.ng,data.context):routeAllowed(witness.route,data.context),"recovered route violates branches");
        // Re-evaluate the recovered route; do not expose an unchecked predecessor chain.
        std::set<int> seen;double time=start.startTime,load=0,cost=0,dualSum=0;
        Location previous=start.location;
        for(int id:witness.route.customerSequence) {
            budget.check();require(data.ng || seen.insert(id).second,"repeated customer in recovered route");
            const auto& c=data.stage.customers.at(data.index.at(id)-1);
            const double length=routeOptDistance(previous,c.location);
            cost=checked(cost+length);load=checked(load+c.demand);
            const double begin=std::max(checked(time+length),c.readyTime);
            require(begin<=c.dueDate+TOLERANCE && (duals.relaxCapacity || load<=start.remainingCapacity+TOLERANCE),"invalid recovered route");
            time=checked(begin+c.serviceTime);previous=c.location;
            dualSum=checked(dualSum+customerDual(data.index.at(id)));
        }
        const double last=routeOptDistance(previous,data.stage.returnDepot.location);
        cost=checked(cost+last);
        require(checked(time+last)<=data.stage.returnDepot.deadline+TOLERANCE,"invalid recovered return");
        double rc=checked(weight*cost-dualSum);
        if(start.kind==StartKind::External)rc=checked(rc-duals.externalStarts.at(start.startKey));
        if(data.ng && !duals.branches.empty())for(const auto& a:routeBranchArcs(witness.route,data.context.strategy))
            if(auto it=duals.branches.find(a);it!=duals.branches.end())rc=checked(rc-it->second);
        if(data.cuts)for(auto [cut,value]:evaluateCuts(*data.cuts,witness.route))rc=checked(rc-value*duals.cutDuals.at(cut));
        require(near(cost,expectedCost) && near(rc,expectedRc),"recovered cost/rc mismatch");
        witness.cost=cost;witness.reducedCost=rc;
        return witness;
    }
    StartPricingResult Work::result() const {
        StartPricingResult result;result.startKey=start.startKey;
        if(bestLabel==NO_LABEL)return result;
        auto witness=recover(bestLabel,bestCost,bestRc);
        result.hasFeasibleRoute=true;result.minimumReducedCost=witness.reducedCost;result.bestRoute=std::move(witness);
        return result;
    }
    std::vector<PricedRoute> Work::candidates(const StartPricingResult& answer) const {
        std::vector<PricedRoute> out;
        if(!answer.minimumReducedCost || *answer.minimumReducedCost>=RC_TOLERANCE)return out;
        out.push_back(*answer.bestRoute); // Always retain the minimum witness, including ties.
        std::vector<PricedRoute> others;
        auto pending=negativeLabels;
        std::sort(pending.begin(),pending.end(),[](const auto& a,const auto& b){return std::tie(a.rc,a.id)<std::tie(b.rc,b.id);});
        for(const auto& label:pending)if(label.id!=bestLabel) {
            if(budget.options.routeoptSupply && (others.size()+1>=budget.options.maxNegativeRoutesPerStart ||
                std::abs(label.rc-(others.empty()?answer.bestRoute->reducedCost:others.back().reducedCost))<TOLERANCE))continue;
            auto r=recover(label.id,label.cost,label.rc);
            if(r.reducedCost<RC_TOLERANCE)others.push_back(std::move(r));
        }
        const auto less=[](const PricedRoute& a,const PricedRoute& b) {
            return a.reducedCost<b.reducedCost || (a.reducedCost==b.reducedCost && a.route.customerSequence<b.route.customerSequence);
        };
        std::sort(others.begin(),others.end(),less);
        std::set<std::vector<int>> seen{answer.bestRoute->route.customerSequence};
        for(auto& r:others) {
            if(out.size()>=budget.options.maxNegativeRoutesPerStart)break;
            if(seen.insert(r.route.customerSequence).second)out.push_back(std::move(r));
        }
        std::sort(out.begin(),out.end(),less);return out;
    }
}
