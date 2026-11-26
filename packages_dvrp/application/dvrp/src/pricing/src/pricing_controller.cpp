/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Resource propagation, exact dominance and predecessor recovery adapted from
 * pricing_functors.hpp, dominance.hpp, write_columns_from_pricing.hpp.
 * DVRP: start-specific resources, independent sink, optional ng/RCC/lm-SRC, stable indices.
 * Stage validation mirrors the independent production RMP boundary. */
#include "pricing_internal.hpp"
#include "cut_controller.hpp"
#include "rcc_controller.hpp"
#include "lm_src_controller.hpp"
#include <iterator>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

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
        if(options.level!=PricingLevel::Exact && elapsed>=options.heuristicTimeLimitSeconds)
            throw HeuristicQuotaReached{};
    }
    Work::Work(const PreparedStage& p,const StartSpec& k,const RmpDuals& d,const Budget& b,PricingStatistics& st,SearchWorkspace* memory)
        :data(p),start(k),duals(d),budget(b),stats(st),weight(d.phase==RmpPhase::Cost?1.:0.),
         sourceDistances(p.shared->sourceDistances.at(k.startKey)),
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
            for(int j:c.memory) {
                budget.check();
                lmVisits.at(j).push_back({slot,Rank1Cuts::multiplier(c,j)});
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
        Label source;source.time=k.startTime;
        source.rc=k.kind==StartKind::External ? -d.externalStarts.at(k.startKey):0;
        retain(source);
    }
    double Work::arc(int from,int to) const {
        return from==0?sourceDistances.at(to):data.distances.at(from).at(to);
    }
    double Work::branchDual(int from,int to) const {
        if(!data.ng || duals.branches.empty())return 0;
        auto ep=[&](int i){return i==0?ArcEndpoint{ArcEndpointKind::Source,0}:
            i==data.n()+1?ArcEndpoint{ArcEndpointKind::Return,0}:
            ArcEndpoint{ArcEndpointKind::Customer,data.stage.customers[i-1].id};};
        auto it=duals.branches.find(projectArc(start.startKey,ep(from),ep(to),data.context.strategy));
        return it==duals.branches.end()?0:it->second;
    }
    double Work::cutDual(int from,int to) const {
        double sum=0;
        if(data.cuts && from>0 && to<=data.n())for(const auto& c:data.cuts->definitions)
            if(c.family==Cuts::CutFamily::Rcc && RCCs::internalConnection(c,from,to))sum=checked(sum+duals.cutDuals.at(c.id));
        return sum;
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
    std::optional<Label> Work::extend(std::size_t parent,int j) {
        budget.checkSearch();
        const auto& previous=labels.at(parent);
        if(previous.visited.test(j) || (data.ng && previous.visits>=static_cast<std::size_t>(data.n())))return {};
        if(previous.pendingNext!=-1 && previous.pendingNext!=j)return {};
        if(!arcAllowed(previous.vertex,j))return {};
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
        const double begin=std::max(checked(previous.time+length),c.readyTime);
        const double time=checked(begin+c.serviceTime);
        if(load>start.remainingCapacity+TOLERANCE || begin>c.dueDate+TOLERANCE
            || time>data.stage.returnDepot.deadline+TOLERANCE)return {};
        Label next;next.visits=previous.visits+1;next.vertex=j;next.pendingNext=pending;next.time=time;next.load=load;
        next.cost=checked(previous.cost+length);
        next.rc=checked(checked(previous.rc+weight*length)-duals.customers.at(c.id)-branchDual(previous.vertex,j));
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
            next.lmState=row; // insert() consumes the trial row before the next extension.
        }
        next.visited=visited;next.predecessor=parent;
        return next;
    }
    unsigned char Work::residue(const Label& l,std::size_t cut) const {
        return l.lmState==NO_LABEL?0:workspace.lmStates.at(l.lmState*lmPenalties.size()+cut);
    }
    bool Work::dominates(const Label& a,const Label& b) {
        budget.checkSearch();++stats.dominanceChecks;
        if(a.pendingNext!=b.pendingNext)return false;
        // Preserve the baseline's cheap resource tests BEFORE bitset operations.
        if(budget.options.level==PricingLevel::Exact) {
            if(!(a.vertex==b.vertex && a.time<=b.time && a.load<=b.load && a.rc<=b.rc
                && (!data.ng || a.visits<=b.visits) && (a.visited & ~b.visited).none()
                && (a.visited & rfMask)==(b.visited & rfMask)))return false;
            double compensated=a.rc;
            for(std::size_t c=0;c<lmPenalties.size();++c) {
                if(residue(a,c)>residue(b,c))compensated=checked(compensated+lmPenalties[c]);
                if(compensated>b.rc)return false;
            }
            return true;
        }
        // RouteOpt dominance.hpp: LIGHT omits resources/memory, HEAVY omits memory.
        // RF obligations stay identical at ALL levels; expansion validates the selected elementary/ng domain.
        if(a.vertex!=b.vertex || a.rc>b.rc)return false;
        if(budget.options.level==PricingLevel::Heavy && (a.time>b.time || a.load>b.load))return false;
        return (a.visited & rfMask)==(b.visited & rfMask);
    }
    std::size_t Work::retain(Label l) {
        budget.checkSearch();
        if(labels.size()>=budget.options.maxLabels)
            throw Interrupted{PricingStatus::ResourceLimit,"retained label budget exceeded"};
        if(budget.options.level!=PricingLevel::Exact && labels.size()>=budget.options.heuristicMaxLabels)
            throw HeuristicQuotaReached{};
        const auto id=labels.size();
        if(!lmPenalties.empty() && l.lmState==NO_LABEL) {
            if(id>=workspace.lmStates.max_size()/lmPenalties.size())
                throw Interrupted{PricingStatus::ResourceLimit,"lm residue storage limit"};
            workspace.lmStates.resize((id+1)*lmPenalties.size(),0);
            l.lmState=id;
        }
        labels.push_back(std::move(l));++stats.generatedLabels;
        stats.peakRetainedLabels=std::max(stats.peakRetainedLabels,labels.size());
        return id;
    }
    std::optional<std::size_t> Work::insert(std::vector<std::size_t>& list,Label next) {
        for(auto id:list)if(labels[id].active && dominates(labels[id],next))return {};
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
            if(negativeLabels.size()<budget.options.maxNegativeRoutesPerStart)negativeLabels.push_back(next);
            else {auto worst=std::max_element(negativeLabels.begin(),negativeLabels.end(),less);
                  if(less(next,*worst))*worst=next;}
        }
    }
    PricedRoute Work::recover(std::size_t terminal,double expectedCost,double expectedRc) const {
        PricedRoute witness;witness.route.startKey=start.startKey;
        for(auto id=terminal;labels.at(id).vertex!=0;id=labels.at(id).predecessor) {
            budget.check();
            witness.route.customerSequence.push_back(data.stage.customers.at(labels[id].vertex-1).id);
        }
        std::reverse(witness.route.customerSequence.begin(),witness.route.customerSequence.end());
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
            require(begin<=c.dueDate+TOLERANCE && load<=start.remainingCapacity+TOLERANCE,"invalid recovered route");
            time=checked(begin+c.serviceTime);previous=c.location;
            dualSum=checked(dualSum+duals.customers.at(id));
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
        for(const auto& label:negativeLabels)if(label.id!=bestLabel) {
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

namespace RouteOpt::Application::DVRP {
    using namespace PricingDetail;
    struct DVRP_PricingController::Impl {
        PreparedStage data;
        SearchWorkspace workspace;
        std::optional<BucketGraph> graph;
        std::size_t graphBucketCount{};
        Impl(std::shared_ptr<const StageData> s,const BranchContext& c):data(std::move(s),c){}
    };
    DVRP_PricingController::DVRP_PricingController(const StageProblem& s):DVRP_PricingController(s,BranchContext{}){}
    DVRP_PricingController::DVRP_PricingController(const StageProblem& s,const BranchContext& c)
        :DVRP_PricingController(std::make_shared<const StageData>(s),c){}
    DVRP_PricingController::DVRP_PricingController(std::shared_ptr<const StageData> s,const BranchContext& c)
        :impl_(std::make_unique<Impl>(std::move(s),c)){}
    void DVRP_PricingController::bindNg(std::shared_ptr<const NgState> state) {
        if(state)validateNgState(*state,*impl_->data.shared);
        impl_->data.ng=std::move(state);
    }
    void DVRP_PricingController::bindCuts(std::shared_ptr<const CutState> state) {
        if(state)validateCutState(*state,*impl_->data.shared);
        impl_->data.cuts=std::move(state);
    }
    void DVRP_PricingController::bindContext(const BranchContext& c) {
        impl_->data.context=normalizeBranches(impl_->data.stage,c);
    }
    DVRP_PricingController::~DVRP_PricingController()=default;
    PricingResult DVRP_PricingController::price(const RmpDuals& d,const PricingOptions& o) const {
        const auto began=Clock::now();
        PricingResult r;r.stageId=impl_->data.stage.stageId;r.modelRevision=d.modelRevision;r.phase=d.phase;r.backend=o.backend;
        r.context=impl_->data.context;r.level=o.level;r.stamp=d.stamp;r.cuts=impl_->data.cuts;
        try {
            auto require=[](bool ok,const char* why){if(!ok)throw std::invalid_argument(why);};
            require(o.backend==PricingBackend::PlainLabeling || o.backend==PricingBackend::BucketGraph,"unknown pricing backend");
            require(std::isfinite(o.timeLimitSeconds) && o.timeLimitSeconds>=0,"invalid time limit");
            require(o.backend!=PricingBackend::BucketGraph || o.bucketCount>0,"bucketCount must be positive");
            require(o.maxNegativeRoutesPerStart>0,"negative route batch size must be positive");
            require(o.level==PricingLevel::Exact || o.level==PricingLevel::Light || o.level==PricingLevel::Heavy,"unknown pricing level");
            if(o.level!=PricingLevel::Exact)
                require(std::isfinite(o.heuristicTimeLimitSeconds)&&o.heuristicTimeLimitSeconds>=0,"invalid heuristic time quota");
            require(d.phase==RmpPhase::Feasibility || d.phase==RmpPhase::Cost,"invalid RMP phase");
            const auto& data=impl_->data;const auto& s=data.stage;
            require(d.stageId==s.stageId,"dual stage mismatch");
            validateCutDuals(data.cuts,d);
            require(!data.cuts || data.context.strategy!=BranchStrategy::RyanFoster,"RF + cuts is not supported");
            require(data.ng==d.ng && d.stamp.ngRevision==(data.ng?data.ng->revision:0),"dual ng domain mismatch");
            if(data.ng) {
                const auto rows=ngBranchRows(data.context);
                require(rows.size()==d.branches.size(),"branch dual count mismatch");
                for(const auto& a:rows)require(d.branches.contains(a)&&std::isfinite(d.branches.at(a)),"missing branch dual");
            } else require(d.branches.empty(),"branch dual without ng mode");
            require(d.context==data.context,"dual node/branch context mismatch");
            require(d.customers.size()==s.customers.size() && d.externalStarts.size()==s.externalStarts.size(),"dual key count mismatch");
            for(const auto& c:s.customers)require(d.customers.contains(c.id)&&std::isfinite(d.customers.at(c.id)),"missing/nonfinite customer dual");
            for(const auto& k:s.externalStarts)require(d.externalStarts.contains(k.startKey)&&std::isfinite(d.externalStarts.at(k.startKey)),"missing/nonfinite external dual");
            Budget budget{began,o};budget.check();
            bool quotaReached=false;
            auto solveStart=[&](const StartSpec& start) {
                Work w(data,start,d,budget,r.statistics,&impl_->workspace);
                try {
                if(o.backend==PricingBackend::PlainLabeling)runPlain(w);
                else {
                    const BucketGraph* graph=nullptr;std::optional<BucketGraph> fresh;
                    if(o.cacheBucketGraph && impl_->graph && impl_->graphBucketCount==o.bucketCount) {
                        const auto& g=*impl_->graph;
                        if(g.buckets.size()>o.maxGraphNodes || g.adjacencyEntries>o.maxGraphArcs)
                            throw Interrupted{PricingStatus::ResourceLimit,"cached graph exceeds current budget"};
                        ++r.statistics.graphCacheHits;
                        r.statistics.bucketNodes+=g.buckets.size();r.statistics.bucketArcs+=g.successorEntries;
                        r.statistics.dependencyArcs+=g.dependencyEntries;graph=&g;
                    } else {
                        fresh=buildBucketGraph(w);++r.statistics.graphBuilds;
                        if(o.cacheBucketGraph) {
                            impl_->graph=std::move(fresh);impl_->graphBucketCount=o.bucketCount;graph=&*impl_->graph;
                        } else graph=&*fresh;
                    }
                    budget.check();runBucket(w,*graph);
                }
                } catch(const HeuristicQuotaReached&) { quotaReached=true; }
                // Recovery obeys the hard deadline, NOT an exhausted soft search quota.
                auto answer=w.result();
                auto candidates=w.candidates(answer);
                r.candidates.insert(r.candidates.end(),std::make_move_iterator(candidates.begin()),std::make_move_iterator(candidates.end()));
                if(o.level==PricingLevel::Exact)r.starts.push_back(std::move(answer));
            };
            solveStart(s.originStart);
            for(const auto& start:s.externalStarts)solveStart(start);
            budget.check();
            if(o.level==PricingLevel::Exact){r.status=PricingStatus::Complete;r.message="all starts completely priced";}
            else {r.status=quotaReached?PricingStatus::HeuristicLimit:PricingStatus::HeuristicFinished;r.message="heuristic candidates only; no pricing certificate";}
        }catch(const HeuristicQuotaReached&){r.status=PricingStatus::HeuristicLimit;r.message="heuristic search quota; no pricing certificate";}
        catch(const Interrupted& e){r.status=e.status;r.message=e.message;}
        catch(const std::bad_alloc&){r.status=PricingStatus::ResourceLimit;r.message="pricing allocation failed";}
        catch(const std::exception& e){r.status=PricingStatus::Error;r.message=e.what();}
        if(r.status!=PricingStatus::Complete && r.status!=PricingStatus::HeuristicFinished && r.status!=PricingStatus::HeuristicLimit){r.starts.clear();r.candidates.clear();}
        r.seconds=std::chrono::duration<double>(Clock::now()-began).count();
        return r;
    }
}
