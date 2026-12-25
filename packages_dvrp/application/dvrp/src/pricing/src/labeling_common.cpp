/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Resource propagation, exact dominance and predecessor recovery adapted from
 * pricing_functors.hpp, dominance.hpp, write_columns_from_pricing.hpp.
 * DVRP: start-specific resources, independent sink, optional ng/RCC/lm-SRC, stable indices.
 * Stage validation mirrors the independent production RMP boundary. */
#include "pricing_internal.hpp"
#include "safe_arc_filter.hpp"
#include "cut_controller.hpp"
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
    // Adapted from rank1_cuts/chg_rc_getter/src/fill_data.cpp. Keep every
    // nonzero price, including those below the original DUAL_TOLERANCE.
    LmPlan::LmPlan(const PreparedStage& p,const RmpDuals& d,const Budget& budget,int startKey) {
        if(!p.cuts)return;
        const auto& definitions=p.cuts->definitions;
        for(std::size_t i=0;i<definitions.size();++i) {
            budget.check();const auto& c=definitions[i];
            if(c.family!=Cuts::CutFamily::LmSrc)continue;
            const double penalty=-d.cutDuals.at(c.id);
            if(penalty==0.)continue;
            const auto mode=c.byStart.empty()?c.memoryMode:c.byStart.at(startKey).memoryMode;
            rules.push_back({i,penalty,c.denominator,mode==Cuts::LmMemoryMode::Arc});
        }
        if(rules.empty())return;
        if(rules.size()>=absent)throw Interrupted{PricingStatus::ResourceLimit,"lm slot index limit"};
        std::stable_sort(rules.begin(),rules.end(),[](const Rule& a,const Rule& b){return a.penalty>b.penalty;});
        vertices.resize(p.n()+2);
        for(auto& v:vertices){budget.check();v.local.assign(rules.size(),absent);}
        const auto stride=vertices.size(),words=(rules.size()+63)/64;
        for(Slot slot=0;slot<rules.size();++slot) {
            budget.check();const auto& rule=rules[slot];
            const auto& c=definitions[rule.definition];
            const auto* memory=c.byStart.empty()?nullptr:&c.byStart.at(startKey);
            auto touch=[&](int j) {
                auto& v=vertices.at(j);
                if(v.local[slot]!=absent)return;
                v.local[slot]=static_cast<Slot>(v.initial.size());
                const auto add=Rank1Cuts::multiplier(c,j);
                v.initial.push_back(static_cast<unsigned char>(add));
                v.global.push_back(slot);
                v.penalties.push_back(rule.penalty);
                if(add)v.seeds.push_back(v.local[slot]);
            };
            // Reserve a source slot even for a plan shared with other starts.
            // Its value is supplied by the actual forward Work, never by a suffix.
            if(c.mixed())touch(0);
            if(!rule.arc) {
                for(int j:(memory?memory->memory:c.memory))touch(j);
                continue;
            }
            for(int j:c.customers)touch(j); // A base seeds even if no incoming edge was remembered.
            if(edgeRows.empty()) {
                edgeRows.resize(stride*stride);
                edgeBits.resize(words); // Shared all-zero row for unremembered edges.
            }
            for(const auto& [i,j]:(memory?memory->arcMemory:c.arcMemory)) {
                budget.check();touch(i);touch(j);
                auto& row=edgeRows[i*stride+j];
                if(!row) {
                    if(words>edgeBits.max_size()-edgeBits.size())
                        throw Interrupted{PricingStatus::ResourceLimit,"lm arc bitmap limit"};
                    row=edgeRows[j*stride+i]=edgeBits.size();
                    edgeBits.resize(row+words);
                }
                edgeBits[row+slot/64]|=std::uint64_t{1}<<(slot%64);
            }
        }
    }
    RoundCosts::RoundCosts(const PreparedStage& p,const RmpDuals& d,const Budget& b)
        :stride(p.n()+2),rank1(p,d,b,p.stage.originStart.startKey) {
        // Within this invocation, definition order, weights and duals are common.
        // Intern plans by exact memory equality for ALL nonzero-dual rows. A
        // shared plan then also means identical local residue slot numbering.
        std::vector<const Cuts::CutDefinition*> local;
        if(!p.stage.externalStarts.empty())for(const auto& rule:rank1.rules) {
            const auto& cut=p.cuts->definitions.at(rule.definition);
            if(!cut.byStart.empty())local.push_back(&cut);
        }
        if(!local.empty()) {
            std::vector<int> representatives{p.stage.originStart.startKey};
            planIndex.emplace(representatives.front(),0);
            for(const auto& start:p.stage.externalStarts) {
                const int key=start.startKey;
                auto same=[&](int other) {
                    b.check();
                    for(const auto* c:local)
                        if(c->byStart.at(key)!=c->byStart.at(other))return false;
                    return true;
                };
                const auto match=std::find_if(representatives.begin(),representatives.end(),same);
                planIndex.emplace(key,static_cast<std::size_t>(match-representatives.begin()));
                if(match==representatives.end()) {
                    representatives.push_back(key);
                    otherPlans.emplace_back(p,d,b,key);
                }
            }
        }
        customers.resize(p.n()+1);
        for(int j=1;j<=p.n();++j){b.check();customers[j]=d.customers.at(p.stage.customers[j-1].id);}
        // Validated sets contain unique local customer indices. Scatter S x S
        // in definition order: each arc sees precisely its original additions,
        // including tiny duals. As before, reject nonfinite totals only on use.
        if(p.cuts)for(const auto& c:p.cuts->definitions)if(c.family==Cuts::CutFamily::Rcc) {
            b.check();
            if(rcc.empty())rcc.assign(std::size_t(stride)*stride,0.);
            const double dual=d.cutDuals.at(c.id);
            for(int from:c.customers) {
                b.check();
                const auto base=std::size_t(from)*stride;
                for(int to:c.customers)rcc[base+to]+=dual;
            }
        }
        const bool hasRcc=!rcc.empty();
        if(b.options.routeoptSupply && !b.options.safeArcs.enabled) {
            const double weight=d.phase==RmpPhase::Cost?1.:0.;
            arcPrices.resize(std::size_t(stride)*stride);
            for(int i=1;i<=p.n();++i) {
                b.check();
                for(int j=1;j<stride;++j) {
                    const auto at=std::size_t(i)*stride+j;
                    const double other=j<=p.n()?customers[j]:0.;
                    arcPrices[at]=weight*p.distances[i][j]-(.5*customers[i]+.5*other)-(hasRcc?rcc[at]:0.);
                }
            }
        }
    }
    Work::Work(const PreparedStage& p,const StartSpec& k,const RmpDuals& d,const Budget& b,PricingStatistics& st,
               SearchWorkspace* memory,const RoundCosts* preparedCosts,bool seedSource)
        :data(p),start(k),duals(d),budget(b),stats(st),weight(d.phase==RmpPhase::Cost?1.:0.),
         sourceDistances(p.shared->sourceDistances.at(k.startKey)),
         ownedCosts(preparedCosts?std::nullopt:std::optional<RoundCosts>{std::in_place,p,d,b}),
         costs(preparedCosts?*preparedCosts:*ownedCosts),lm(costs.planFor(k.startKey)),
         workspace(memory?*memory:ownedWorkspace),labels(workspace.labels) {
        if(auto it=d.capacityDuals.find(k.startKey);it!=d.capacityDuals.end())halfCapacityDual=.5*it->second;
        workspace.clearLabels(); // No residue survives a pricing call/start.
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
            // Invert projectArc on validated ng rows. Aggregated non-source
            // rows apply at every start; only customer pairs can be reversed.
            for(const auto& [arc,dual]:duals.branches) {
                budget.check();
                if(arc.startKey!=-1 && arc.startKey!=start.startKey)continue;
                const int from=endpoint(arc.from),to=endpoint(arc.to);
                branchContributions[std::size_t(from)*stride+to]=dual;
                if(isUndirectedStrategy(data.context.strategy) && from>0 && to<=data.n())
                    branchContributions[std::size_t(to)*stride+from]=dual;
            }
        }
        Label source;source.time=k.startTime;
        source.rc=k.kind==StartKind::External ? -d.externalStarts.at(k.startKey):0;
        if(seedSource) {
            if(!lm.rules.empty() && !lm.vertices.front().global.empty()) {
                const auto& slots=lm.vertices.front().global;
                workspace.lmStates.resize(slots.size());
                for(LmPlan::Slot i=0;i<slots.size();++i) {
                    const auto& cut=p.cuts->definitions.at(lm.rules[slots[i]].definition);
                    const auto initial=static_cast<unsigned char>(cut.initialNumerator(k.startKey));
                    workspace.lmStates[i]=initial;
                    if(initial)workspace.lmActive.push_back(i);
                }
                source.lmCount=static_cast<LmPlan::Slot>(workspace.lmActive.size());
            }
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
    // Adapted from rank1_cuts/chg_rc_getter/src/update_rc.cpp. Both directions
    // keep the residue of the segment touching the extension/join endpoint.
    unsigned char LmPlan::residue(const SearchWorkspace& m,const Label& l,std::size_t cut) const {
        if(!l.lmCount)return 0;
        const auto offset=vertices[l.vertex].local[cut];
        return offset==absent?0:m.lmStates[l.lmState+offset];
    }
    void LmPlan::extend(SearchWorkspace& m,const Label& previous,Label& next) const {
        // insert/retain consumes this trial before the next extension. Reuse
        // only the tail after the last committed label, even after a rejection.
        const auto& last=m.labels.back();
        const auto& target=vertices[next.vertex];
        next.lmState=last.lmState+vertices[last.vertex].initial.size();
        next.lmBegin=last.lmBegin+last.lmCount;
        const auto width=target.initial.size();
        if(width>m.lmStates.max_size()-next.lmState || width>m.lmActive.max_size()-next.lmBegin)
            throw Interrupted{PricingStatus::ResourceLimit,"lm residue storage limit"};
        m.lmStates.resize(next.lmState+width);
        m.lmActive.resize(next.lmBegin);
        if(!width)return;
        auto* out=m.lmStates.data()+next.lmState;
        std::copy(target.initial.begin(),target.initial.end(),out);
        const auto& origin=vertices[previous.vertex].global;
        for(std::size_t i=0;i<previous.lmCount;++i) {
            const auto active=m.lmActive[previous.lmBegin+i];
            const auto c=origin[active];
            const auto offset=target.local[c];
            if(offset==absent || !retains(c,previous.vertex,next.vertex))continue;
            const int add=out[offset];
            int sum=add+m.lmStates[previous.lmState+active];
            if(sum>=rules[c].denominator) {
                sum-=rules[c].denominator;
                next.rc=checked(next.rc+rules[c].penalty);
            }
            out[offset]=static_cast<unsigned char>(sum);
            if(!add)m.lmActive.push_back(offset); // Carry into target's indices.
        }
        // Seeded slots include both restarts and retained arcs. A carry to
        // exactly zero must not reseed or leave an entry in the active list.
        for(auto offset:target.seeds)if(out[offset])m.lmActive.push_back(offset);
        next.lmCount=static_cast<Slot>(m.lmActive.size()-next.lmBegin);
    }
    bool LmPlan::dominates(const SearchWorkspace& m,const Label& a,const Label& b) const {
        double value=a.rc;
        // Same endpoint: use the active index directly for both states and
        // the compensation, as in Rank1RCController::doR1CDominance.
        const auto& penalties=vertices[a.vertex].penalties;
        for(std::size_t i=0;i<a.lmCount;++i) {
            const auto offset=m.lmActive[a.lmBegin+i];
            if(!b.lmCount || m.lmStates[a.lmState+offset]>m.lmStates[b.lmState+offset]) {
                value=checked(value+penalties[offset]);
                if(value>b.rc)return false;
            }
        }
        return true;
    }
    bool LmPlan::concatenate(double& rc,double cutoff,const SearchWorkspace& front,const Label& a,
                             const SearchWorkspace& back,const Label& b) const {
        const bool shorter=a.lmCount<b.lmCount;
        const auto& l=shorter?a:b;
        const auto& active=shorter?front.lmActive:back.lmActive;
        for(std::size_t i=0;i<l.lmCount;++i) {
            const auto c=vertices[l.vertex].global[active[l.lmBegin+i]];
            if(!retains(c,a.vertex,b.vertex))continue;
            if(residue(front,a,c)+residue(back,b,c)>=rules[c].denominator) {
                rc=checked(rc+rules[c].penalty);
                if(rc>cutoff)return false; // Every remaining carry is nonnegative.
            }
        }
        return true;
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
    std::optional<Label> Work::extend(std::size_t parent,int j,const CompletionGate* gate) {
        budget.checkHotLoop();
        const auto& previous=labels.at(parent);
        // A capacity crossing label remains a complete prefix for return/join.
        // Cutting the NEW load instead would miss demand > half-capacity routes.
        const bool crossesCapacity=previous.load>capacityFrontier;
        if(crossesCapacity) {
            ++stats.capacityFrontierStops;
            if(!collectCapacityCrossings())return {};
        }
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
        auto updatedMemory=[&]() {
            auto visited=previous.visited;
            if(data.ng)visited &= data.ng->neighborhoods.at(j);
            visited.set(j);
            return visited;
        };
        if(hasRfMemory && !rfAllowed(updatedMemory(),false))return {};
        const auto& c=data.stage.customers.at(j-1);
        const double length=arc(previous.vertex,j);
        const double load=checked(previous.load+c.demand);
        const double begin=std::max(checked(*departure+length),c.readyTime);
        const double time=checked(begin+c.serviceTime);
        if((!duals.relaxCapacity && load>start.remainingCapacity+TOLERANCE) || begin>c.dueDate+TOLERANCE
            || time>data.stage.returnDepot.deadline+TOLERANCE)return {};
        // RouteOpt's time resource is service START, not completion. Keep
        // completion on the label for travel, waits and the return deadline.
        // initializeLabels seeds feasible one-customer paths in both directions;
        // updateLabel applies the split only on the next extension.
        if(crossesCapacity || (budget.options.routeoptSupply?(parent!=0 && begin>forwardLimit):time>forwardLimit)) {
            if(budget.options.frontierJoins) {
                if(budget.options.routeoptSupply)crossingsByArc[{previous.vertex,j}].push_back({parent,time});
                else frontier.push_back({parent,j});
                ++stats.frontierConnections;
            }
            return {};
        }
        if(gate && !gate->accepts(true,workspace,previous,j,time))return {};
        Label next;next.visits=previous.visits+1;next.vertex=j;next.pendingNext=pending;next.time=time;next.load=load;
        next.cost=checked(previous.cost+length);
        if(!costs.arcPrices.empty())next.rc=checked(previous.rc+arcPrice(previous.vertex,j,length));
        else {
            next.rc=checked(checked(previous.rc+weight*length)-customerDual(j)-branchDual(previous.vertex,j));
            if(data.cuts)next.rc=checked(next.rc-cutDual(previous.vertex,j));
        }
        if(!lm.rules.empty())lm.extend(workspace,previous,next);
        // updateLabel only materializes pi for a feasible extension on
        // this side of the split. Crossings keep the parent's memory.
        next.visited=updatedMemory();next.predecessor=parent;
        return next;
    }
    bool Work::dominates(const Label& a,const Label& b) {
        // Enumeration does not screen by reduced cost before calling us.
        if(a.vertex==b.vertex && a.rc<=budget.dominanceLimit(b.rc))return dominanceCore(a,b);
        budget.checkDominance();++stats.dominanceChecks;
        return false;
    }
    bool Work::dominanceCore(const Label& a,const Label& b) {
        assert(a.vertex==b.vertex && a.rc<=budget.dominanceLimit(b.rc));
        budget.checkDominance();++stats.dominanceChecks;
        if(a.pendingNext!=b.pendingNext)return false;
        // With a time-dependent mask and no jumps, even labels in the SAME
        // current bin can reach different future bins. Earlier does not imply
        // the ability to simulate the later suffix; compare identical times only.
        if(safeFilter && !budget.options.safeArcs.jumpArcs && a.time!=b.time)return false;
        // Preserve the baseline's cheap resource tests BEFORE bitset operations.
        if(budget.options.level==PricingLevel::Exact) {
            if(!(a.time<=b.time && (duals.relaxCapacity || a.load<=b.load)))return false;
            if(data.ng) {
                if(visitLimitCertified)++stats.visitComparisonsSkipped;
                else if(a.visits>b.visits)return false;
            }
            if(((a.visited & b.visited) ^ a.visited).any()
                || (hasRfMemory && (a.visited & rfMask)!=(b.visited & rfMask)))return false;
            if(a.lmCount && !lm.dominates(workspace,a,b))return false;
            if(visitLimitCertified && a.visits>b.visits)++stats.forwardReverseVisitDominations;
            return true;
        }
        // RouteOpt dominance.hpp: LIGHT omits resources/memory, HEAVY omits memory.
        // RF obligations stay identical at ALL levels; expansion validates the selected elementary/ng domain.
        if(budget.options.level==PricingLevel::Heavy && (a.time>b.time || (!duals.relaxCapacity && a.load>b.load)))return false;
        return !hasRfMemory || (a.visited & rfMask)==(b.visited & rfMask);
    }
    std::size_t Work::retain(Label l) {
        budget.checkHotLoop();
        if(otherRetainedLabels>=budget.options.maxLabels || labels.size()>=budget.options.maxLabels-otherRetainedLabels)
            throw Interrupted{PricingStatus::ResourceLimit,"retained label budget exceeded"};
        if(budget.options.level!=PricingLevel::Exact) {
            const auto limit=budget.heuristicLabelLimit();
            if(otherRetainedLabels>=limit || labels.size()>=limit-otherRetainedLabels)throw HeuristicQuotaReached{};
        }
        const auto id=labels.size();
        labels.push_back(std::move(l));++stats.generatedLabels;
        stats.peakRetainedLabels=std::max(stats.peakRetainedLabels,labels.size()+otherRetainedLabels);
        return id;
    }
    std::optional<std::size_t> Work::insert(std::vector<std::size_t>& list,Label next) {
        return insertUndominated(*this,workspace,budget,list,std::move(next));
    }
    void Work::complete(std::size_t id) {
        budget.checkHotLoop();
        const auto& l=labels.at(id);
        if(l.vertex==0 && start.kind==StartKind::Origin)return;
        if(l.pendingNext!=-1)return;
        if(!rfAllowed(l.visited,true) || !arcAllowed(l.vertex,data.n()+1))return;
        const double length=arc(l.vertex,data.n()+1);
        if(checked(l.time+length)>data.stage.returnDepot.deadline+TOLERANCE)return;
        const auto sink=data.n()+1;
        const double rc=checked(costs.arcPrices.empty()?l.rc+weight*length-branchDual(l.vertex,sink):
            l.rc+arcPrice(l.vertex,sink,length)),cost=checked(l.cost+length);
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
