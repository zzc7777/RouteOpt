/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * Sources: branching/common/initial_screen.hpp, candidate_testing.hpp,
 * bkf_get_k.cpp, bkf_update.cpp and helper_bkf.cpp in the original tree.
 * DVRP differences: stage-private state; deterministic ties; only complete
 * paired observations rank; ratio clipping on the aligned path only; no ML. BKF scans bounded
 * integer K with the original 100-panel Simpson objective instead of gamma/root
 * range reduction. These are scoring heuristics, NEVER pruning certificates. */
#include "branch_testing.hpp"
#include "route_opt_macro.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace RouteOpt::Application::DVRP {
    namespace {
        constexpr double scoreFloor=1e-6;
        constexpr double maxAlpha=.8,discount=.72;
        void require(bool ok,const char* why){if(!ok)throw std::invalid_argument(why);}
        std::size_t index(ProbeLevel level){
            const auto i=static_cast<std::size_t>(level);require(i<3,"unknown branch probe level");return i;
        }
        bool finiteNonnegative(double value){return std::isfinite(value) && value>=0.;}
        std::optional<double> lift(const BranchProbeSample& sample,double parent){
            if(!sample.completed || !sample.objective || !std::isfinite(*sample.objective) ||
                !std::isfinite(parent) || !finiteNonnegative(sample.seconds))return {};
            const double delta=*sample.objective-parent;
            return std::isfinite(delta)?std::optional<double>{delta}:std::nullopt;
        }
        // Original getRealTk objective, evaluated in logs to avoid overflowing
        // B^(1/(1-alpha)). beta<=16 and alpha<=.8 also bound the exponent.
        long double modelCost(double omega,double alpha,double beta,std::size_t k){
            constexpr int panels=100;
            const long double logB=static_cast<long double>(beta)*std::log(2.L);
            auto integrand=[&](int i)->long double {
                if(i==0)return k==1?std::exp(logB/(1-alpha)):0.L;
                const long double x=static_cast<long double>(i)/panels;
                return std::exp(std::log(static_cast<long double>(k))+
                    (static_cast<long double>(k)-1)*std::log(x)+logB/(alpha*x+1-alpha));
            };
            long double sum=integrand(0)+integrand(panels);
            for(int i=1;i<panels;++i)sum+=(i%2?4:2)*integrand(i);
            return (omega+static_cast<long double>(k))*sum/(3*panels);
        }
    }
    void validateBranchTestingOptions(const BranchTestingOptions& o){
        require(o.lpCandidates>0 && o.heuristicCandidates>0 && o.exactCandidates>0,
            "branch testing candidate counts must be positive");
        require(o.maxHeuristicIterations>0 && o.maxExactIterations>0 && o.maxLabels>0,
            "branch testing iteration/label counts must be positive");
        require(finiteNonnegative(o.nodeSeconds) && finiteNonnegative(o.stageSeconds) &&
            finiteNonnegative(o.lpSeconds) && finiteNonnegative(o.heuristicSeconds) && finiteNonnegative(o.exactSeconds),
            "branch testing times must be finite and nonnegative");
    }
    BranchTestingState::BranchTestingState(std::size_t stageId,BranchStrategy strategy)
        :stageId_(stageId),strategy_(strategy){
        require(strategy==BranchStrategy::None || strategy==BranchStrategy::RyanFoster || isArcStrategy(strategy),
            "unknown branch testing strategy");
    }
    BranchDecision BranchTestingState::key(const BranchCandidate& candidate) const {
        require(std::isfinite(candidate.flow) && candidate.flow>0 && candidate.flow<1,"nonfractional branch testing candidate");
        require(strategy_==BranchStrategy::RyanFoster?std::holds_alternative<RfDecision>(candidate.decision):
            isArcStrategy(strategy_) && std::holds_alternative<ArcDecision>(candidate.decision),"branch testing candidate strategy mismatch");
        auto result=candidate.decision;
        std::visit([](auto& d){if constexpr(requires {d.together;})d.together=false;else d.use=false;},result);
        return result;
    }
    std::optional<long double> BranchTestingState::historyScore(const BranchCandidate& candidate) const {
        const auto found=history_.find(key(candidate));if(found==history_.end())return {};
        // Never mix a higher-quality observation on one side with a lower-quality
        // observation on the other. Original order: exact, heuristic, then LP.
        for(std::size_t level=3;level-->0;){const auto& sides=found->second[level];
            if(!sides[0].count || !sides[1].count)continue;
            const long double down=std::max(sides[0].sum/sides[0].count,static_cast<long double>(scoreFloor));
            const long double up=std::max(sides[1].sum/sides[1].count,static_cast<long double>(scoreFloor));
            // Log product has exactly the same ordering without score overflow.
            return std::log(down)+std::log(up)+std::log(static_cast<long double>(candidate.flow))+
                std::log(1-static_cast<long double>(candidate.flow));
        }
        return {};
    }
    std::vector<BranchCandidate> BranchTestingState::screen(std::span<const BranchCandidate> candidates,
        std::size_t cap,bool useHistory){
        struct Scored {BranchCandidate candidate;long double score;};
        std::vector<Scored> historical,fractional;std::set<BranchDecision> seen;
        for(const auto& candidate:candidates){require(seen.insert(key(candidate)).second,"duplicate branch testing candidate");
            const auto score=useHistory?historyScore(candidate):std::nullopt;
            if(score)historical.push_back({candidate,*score});
            else fractional.push_back({candidate,std::abs(static_cast<long double>(candidate.flow)-.5L)});
        }
        std::sort(historical.begin(),historical.end(),[&](const auto& a,const auto& b){
            return a.score!=b.score?a.score>b.score:key(a.candidate)<key(b.candidate);});
        std::sort(fractional.begin(),fractional.end(),[&](const auto& a,const auto& b){
            return a.score!=b.score?a.score<b.score:key(a.candidate)<key(b.candidate);});
        const auto count=std::min(cap,candidates.size());
        auto h=std::min(historical.size(),count/2),f=std::min(fractional.size(),count-h);
        if(f<count-h)h=std::min(historical.size(),count-f);
        std::vector<BranchCandidate> result;result.reserve(h+f);
        for(std::size_t i=0;i<h;++i)result.push_back(historical[i].candidate);
        for(std::size_t i=0;i<f;++i)result.push_back(fractional[i].candidate);
        statistics_.historyHits+=h;return result;
    }
    bool BranchTestingState::record(const BranchProbeSample& sample,double parentObjective){
        const auto level=index(sample.level);const auto delta=lift(sample,parentObjective);
        if(!delta || *delta<-scoreFloor)return false;
        const auto identity=key(sample.candidate);auto& mean=history_[identity][level][sample.side?1:0];
        // Count zero lifts too: discarding them biases the historical mean upward.
        // A tiny numerical decline is zero, not a fabricated positive observation.
        const long double next=mean.sum+std::max(*delta,0.);
        if(!std::isfinite(next) || mean.count==std::numeric_limits<std::size_t>::max())return false;
        mean.sum=next;++mean.count;++statistics_.samples;return true;
    }
    std::vector<BranchCandidate> BranchTestingState::rankRouteOpt(std::span<const BranchCandidate> candidates,
        std::span<const BranchProbeSample> samples,double parentObjective) {
        // candidate_testing.hpp::reviseExtremeUnbalancedScore. Compute the
        // ratio comparison in logs to avoid overflow for tiny improvements.
        struct Pair {
            std::array<std::optional<BranchProbeSample>,2> sides;
            long double logRatio{};
        };
        std::map<BranchDecision,Pair> pairs;
        std::optional<std::size_t> level;
        for(const auto& sample:samples) {
            const auto k=index(sample.level);
            require(!level||*level==k,"mixed trial phases");level=k;
            const auto gain=lift(sample,parentObjective);
            if(!gain)continue;
            auto& entry=pairs[key(sample.candidate)].sides[sample.side?1:0];
            require(!entry,"duplicate completed branch side");
            entry=sample;
            // The private working copy is in gains, so its base is zero.
            entry->objective=std::max(*gain,scoreFloor);
        }
        std::size_t count=0;long double sum=0;
        for(auto& [id,p]:pairs)if(p.sides[0]&&p.sides[1]) {
            p.logRatio=std::abs(std::log(static_cast<long double>(*p.sides[0]->objective))-
                                std::log(static_cast<long double>(*p.sides[1]->objective)));
            sum+=p.logRatio;++count;
        }
        const auto cutoff=(count?sum/count:0)+std::log(3.L);
        double maxBalanced=0;
        for(const auto& [id,p]:pairs)if(p.sides[0]&&p.sides[1]&&p.logRatio<=cutoff)
            maxBalanced=std::max({maxBalanced,*p.sides[0]->objective,*p.sides[1]->objective});
        std::vector<BranchProbeSample> adjusted;adjusted.reserve(count*2);
        for(auto& [id,p]:pairs)if(p.sides[0]&&p.sides[1]) {
            if(p.logRatio>cutoff) {
                const bool right=*p.sides[1]->objective>=*p.sides[0]->objective;
                auto& larger=*p.sides[right]->objective;
                larger=std::min(maxBalanced,larger);
            }
            for(auto& s:p.sides)adjusted.push_back(std::move(*s));
        }
        auto result=rank(candidates,adjusted,0.,candidates.size());
        for(const auto& sample:adjusted)record(sample,0.);
        return result;
    }
    std::vector<BranchCandidate> BranchTestingState::rank(std::span<const BranchCandidate> candidates,
        std::span<const BranchProbeSample> samples,double parentObjective,std::size_t cap) const {
        std::map<BranchDecision,std::size_t> locations;
        for(std::size_t i=0;i<candidates.size();++i)
            require(locations.emplace(key(candidates[i]),i).second,"duplicate branch testing candidate");
        std::vector<std::array<std::optional<double>,2>> deltas(candidates.size());
        std::optional<std::size_t> level;
        for(const auto& sample:samples){const auto at=index(sample.level);
            require(!level || *level==at,"mixed levels in branch testing rank");level=at;
            const auto found=locations.find(key(sample.candidate));
            require(found!=locations.end() && sample.candidate.flow==candidates[found->second].flow,
                "branch probe does not match candidate snapshot");
            const auto delta=lift(sample,parentObjective);if(!delta)continue;
            auto& side=deltas[found->second][sample.side?1:0];
            require(!side,"duplicate completed branch probe side");side=std::max(*delta,scoreFloor);
        }
        struct Scored {std::size_t position;std::optional<long double> score;};
        std::vector<Scored> order;order.reserve(candidates.size());
        for(std::size_t i=0;i<candidates.size();++i){const auto& d=deltas[i];
            order.push_back({i,d[0] && d[1]?std::optional<long double>{std::log(static_cast<long double>(*d[0]))+
                std::log(static_cast<long double>(*d[1]))}:std::nullopt});}
        std::stable_sort(order.begin(),order.end(),[](const auto& a,const auto& b){
            if(bool(a.score)!=bool(b.score))return bool(a.score);
            return a.score && b.score && *a.score>*b.score;});
        std::vector<BranchCandidate> result;result.reserve(std::min(cap,candidates.size()));
        for(std::size_t i=0;i<std::min(cap,order.size());++i)result.push_back(candidates[order[i].position]);
        return result;
    }
    BranchKChoice BranchTestingState::bestK(ProbeLevel level,std::size_t available,std::size_t cap,
        std::optional<double> upperBound,double lowerBound,std::size_t population){
        const auto at=index(level);++statistics_.bkfCalls;
        const auto fixed=std::min(cap,available);
        // bkf_update.cpp::evaluateM1 fixes alpha from M and N. The
        // screening step, not the calibration ratio, uses availability.
        const auto denominator=population?population:available;
        const double alpha=denominator?std::min(maxAlpha,double(cap)/double(denominator)):0.;
        BranchKChoice choice{fixed,alpha,false};
        auto finish=[&]{statistics_.lastK[at]=choice.count;if(choice.adapted)++statistics_.bkfAdaptations;return choice;};
        const bool first=!initialized_[at];initialized_[at]=true;
        if(first && population && cap) {
            choice.count=std::min(population,available);
            return finish();
        }
        // Bound this numerical policy independently of an arbitrarily large user
        // count; beyond this allowance the unchanged configured cap is returned.
        if(first || fixed<=1 || fixed>4096 || !upperBound || !std::isfinite(*upperBound) || !std::isfinite(lowerBound) ||
            !std::isfinite(statistics_.f) || !std::isfinite(statistics_.rBest) || statistics_.rBest<=0)return finish();
        const bool aligned=statistics_.timedNodes && at<statistics_.sideTime.size();
        if(!aligned && (!statistics_.nodeObservations || !statistics_.testingPairs[at]))return finish();
        const double testing=aligned?statistics_.sideTime[at]:statistics_.testingSeconds[at]/statistics_.testingPairs[at];
        const double node=aligned?statistics_.nodeTime[at]:statistics_.nodeSeconds/statistics_.nodeObservations;
        if(!std::isfinite(testing) || testing<=0 || (aligned && testing<TOLERANCE) || !finiteNonnegative(node))return finish();
        const double gap=*upperBound-lowerBound-statistics_.f;
        if(!std::isfinite(gap))return finish();
        const double beta=std::max(gap/statistics_.rBest,0.);
        const double omega=std::max(node/testing,1.);
        if(!std::isfinite(beta) || beta>16 || !std::isfinite(omega))return finish();
        if(beta==0){choice.count=1;choice.adapted=choice.count!=fixed;return finish();}
        long double best=std::numeric_limits<long double>::infinity();std::size_t selected=1;
        for(std::size_t k=1;k<=fixed;++k){const auto cost=modelCost(omega,alpha,beta,k);
            if(!std::isfinite(cost))return finish();
            if(cost<best){best=cost;selected=k;}
        }
        choice.count=selected;choice.adapted=selected!=fixed;return finish();
    }
    void BranchTestingState::observeNode(double liftValue,std::size_t depth,bool side,std::size_t selectedK,
        double alpha,double nodeSeconds){
        if(finiteNonnegative(nodeSeconds) && std::isfinite(statistics_.nodeSeconds+nodeSeconds)){
            statistics_.nodeSeconds+=nodeSeconds;++statistics_.nodeObservations;
        }
        if(!std::isfinite(liftValue) || liftValue<-scoreFloor || !selectedK || !std::isfinite(alpha) || alpha<0 || alpha>maxAlpha)return;
        // The original geometric update floors zero lift; retain that observation
        // instead of learning exclusively from successful positive improvements.
        const double revised=std::max(liftValue,scoreFloor)/(1-alpha/(static_cast<double>(selectedK)+1));
        if(!std::isfinite(revised) || revised<=0)return;
        auto& pair=depths_[depth];auto& mean=pair[side?1:0];
        const long double next=mean.logSum+std::log(static_cast<long double>(revised));
        if(!std::isfinite(next) || mean.count==std::numeric_limits<std::size_t>::max())return;
        mean.logSum=next;++mean.count;
        auto both=[](const auto& p){return p[0].count && p[1].count;};
        auto combined=[](const auto& p){return std::exp((p[0].logSum/p[0].count+p[1].logSum/p[1].count)/2);};
        long double current=revised;
        if(both(pair))current=combined(pair);
        else {bool found=false;for(const auto& [unused,p]:depths_){(void)unused;if(!both(p))continue;
            const auto value=combined(p);if(!found || value<current){current=value;found=true;}}}
        const double discounted=static_cast<double>(current*discount);
        if(std::isfinite(discounted) && discounted>0)statistics_.rBest=discounted;
    }
    void BranchTestingState::observeTesting(ProbeLevel level,double seconds,std::size_t pairs){
        const auto at=index(level);
        if(!pairs || !finiteNonnegative(seconds) || !std::isfinite(statistics_.testingSeconds[at]+seconds) ||
            pairs>std::numeric_limits<std::size_t>::max()-statistics_.testingPairs[at])return;
        statistics_.testingSeconds[at]+=seconds;statistics_.testingPairs[at]+=pairs;
    }
    void BranchTestingState::observeRouteOptTimes(double cgSeconds,const std::array<double,3>& seconds,
                                                  const std::array<std::size_t,3>& sides) {
        // candidate_selector::updateBKFtime: each level estimates a ONE-side
        // cost, and the node cost includes half of the other testing levels.
        if(!finiteNonnegative(cgSeconds+seconds[0]+seconds[1]+seconds[2]) ||
           !finiteNonnegative(cgSeconds) || !std::all_of(seconds.begin(),seconds.end(),finiteNonnegative))return;
        auto& s=statistics_;
        const double n=static_cast<double>(++s.timedNodes);
        for(std::size_t i=0;i<2;++i) {
            if(sides[i])s.sideTime[i]+=(seconds[i]/sides[i]-s.sideTime[i])/n;
            s.nodeTime[i]+=(cgSeconds+(seconds[1-i]+seconds[2])*.5-s.nodeTime[i])/n;
        }
    }
    void BranchTestingState::observeF(double gap){
        if(finiteNonnegative(gap))statistics_.f=std::max(statistics_.f,gap);
    }
}
