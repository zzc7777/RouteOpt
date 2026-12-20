/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of rounded_cap_cuts/coefficient_getter/include/get_rcc_coefficient.hpp
 * RCC_FORM_1 and chg_rc_getter/src/get_chg_rcc_rc.cpp: count EVERY internal connection.
 * C1 separation also adapts separation/src/generate_rcc.cpp. The virtual depot
 * is ONLY a candidate-search projection, never a change to the multi-start model. */
#include "rcc_controller.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <map>
#include <set>
#include "capsep.h"
#include "cnstrmgr.h"
#include "dvrp_guard.hpp"
namespace RouteOpt::RCCs {
namespace {
std::uint64_t integer(double x) {
    // Doubles above this boundary cannot distinguish all successive integers.
    if(!std::isfinite(x) || x<0 || x>9007199254740991. || std::floor(x)!=x)
        throw std::invalid_argument("RCC demand/capacity outside exact nonnegative integer range");
    return static_cast<std::uint64_t>(x);
}
}
int internalRhs(std::span<const double> demands,double capacity) {
    const auto q=integer(capacity);
    if(q==0 || demands.empty() || demands.size()>static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::invalid_argument("RCC needs positive Q and a nonempty bounded customer set");
    std::uint64_t sum=0;
    for(double demand:demands) {
        const auto d=integer(demand);
        if(d>q)throw std::invalid_argument("RCC customer demand exceeds standard capacity");
        if(sum>std::numeric_limits<std::uint64_t>::max()-d)throw std::overflow_error("RCC demand sum overflow");
        sum+=d;
    }
    const auto vehicles=sum/q+(sum%q!=0);
    if(vehicles>demands.size())throw std::logic_error("negative RCC RHS");
    return static_cast<int>(demands.size()-vehicles);
}
bool internalConnection(const Cuts::CutDefinition& c,int from,int to) {
    return std::binary_search(c.customers.begin(),c.customers.end(),from)
        && std::binary_search(c.customers.begin(),c.customers.end(),to);
}
int internalCoefficient(const Cuts::CutDefinition& c,std::span<const int> seq) {
    int total=0;
    for(std::size_t j=1;j<seq.size();++j)if(internalConnection(c,seq[j-1],seq[j])) {
        if(total==std::numeric_limits<int>::max())throw std::overflow_error("RCC coefficient overflow");
        ++total;
    }
    return total;
}
RccProjection projectFlows(int n,std::span<const Cuts::CutColumnView> columns,Cuts::SeparationWork& work) {
    if(n<0 || n>1000)throw std::invalid_argument("CVRPSEP projection customer range");
    std::map<std::pair<int,int>,double> flow;
    auto edge=[&](int a,int b,double w) {
        work.check();if(a==b)throw std::invalid_argument("CVRPSEP does not accept self loops");
        if(a>b)std::swap(a,b);
        auto& value=flow[{a,b}];value+=w;
        if(!std::isfinite(value))throw std::invalid_argument("nonfinite edge flow");
    };
    for(const auto& col:columns) {
        work.check();if(!std::isfinite(col.weight)||col.weight<0)throw std::invalid_argument("negative/nonfinite route weight");
        int previous=n+1;
        for(int i:col.customers) {
            work.check();if(i<1||i>n)throw std::invalid_argument("non-customer in projection");
            if(col.weight>0)edge(previous,i,col.weight);previous=i;
        }
        if(!col.customers.empty() && col.weight>0)edge(previous,n+1,col.weight);
    }
    RccProjection p;
    for(auto [key,value]:flow){work.check();p.tail.push_back(key.first);p.head.push_back(key.second);p.value.push_back(value);}
    return p;
}
Cuts::RccSeparationResult separateRcc(std::span<const double> demands,double capacity,
    std::span<const Cuts::CutColumnView> columns,std::span<const Cuts::CutDefinition> existing,
    const Cuts::RccSeparationOptions& options,Cuts::SeparationWork& work) {
    using namespace Cuts;
    RccSeparationResult result;const auto began=std::chrono::steady_clock::now();
    DvrpCvrpsep::Statistics memory;
    try {
        work.check();
        if(!std::isfinite(options.violationTolerance)||options.violationTolerance<=0 || options.maxCandidates>10000)
            throw std::invalid_argument("invalid RCC separation options");
        const auto active=std::count_if(existing.begin(),existing.end(),[](const auto& c){return c.family==CutFamily::Rcc;});
        if(!options.maxCandidates || !options.maxNewCuts || active>=options.maxActiveCuts)
            throw SeparationStop{SeparationStatus::SoftLimit};
        const auto n=demands.size();
        bool supported=n>0 && n<=1000 && std::isfinite(capacity) && capacity>0 && std::floor(capacity)==capacity;
        long double total=0;
        for(double q:demands) {work.check();supported=supported && std::isfinite(q) && q>0 && q<=capacity && std::floor(q)==q;total+=q;}
        // Legacy greedy/flow routines use int indices, integer sums and double capacity ratios.
        supported=supported && capacity<=1000000000. && total<=1000000000.;
        for(const auto& col:columns)for(std::size_t j=1;j<col.customers.size();++j){work.check();if(col.customers[j]==col.customers[j-1])supported=false;}
        if(!supported) {result.status=SeparationStatus::Skipped;result.message="CVRPSEP unsupported range, zero demand, empty stage or self loop";}
        else {
            auto graph=projectFlows(static_cast<int>(n),columns,work);
            std::vector<double> degree(n+2),demand(1,0);demand.insert(demand.end(),demands.begin(),demands.end());
            for(std::size_t e=1;e<graph.value.size();++e){work.check();degree[graph.tail[e]]+=graph.value[e];degree[graph.head[e]]+=graph.value[e];}
            for(std::size_t i=1;i<=n;++i)if(std::abs(degree[i]-2)>1e-6) {
                result.message="CVRPSEP skipped: projected customer degree outside tolerance";
                throw SeparationStop{SeparationStatus::Skipped};
            }
            std::vector<std::vector<int>> proposed;
            {
                DvrpCvrpsep::Guard guard([&]{work.check();},memory,work.budget.maxLibraryBytes);
                CnstrMgrPointer oldCuts=nullptr,newCuts=nullptr;
                CMGR_CreateCMgr(&oldCuts,static_cast<int>(options.maxCandidates));
                CMGR_CreateCMgr(&newCuts,static_cast<int>(options.maxCandidates));
                char ignoredFeasible=0;double ignoredViolation=0;
                CAPSEP_SeparateCapCuts(static_cast<int>(n),demand.data(),capacity,
                    static_cast<int>(graph.value.size()-1),graph.tail.data(),graph.head.data(),graph.value.data(),
                    oldCuts,static_cast<int>(options.maxCandidates),1e-6,options.violationTolerance,
                    &ignoredFeasible,&ignoredViolation,newCuts);
                for(int j=0;j<newCuts->Size;++j) {
                    work.check();const auto* cut=newCuts->CPL[j];
                    if(cut->CType!=CMGR_CT_CAP)continue;
                    proposed.emplace_back(cut->IntList+1,cut->IntList+1+cut->IntListSize);
                }
                CMGR_FreeMemCMgr(&newCuts);CMGR_FreeMemCMgr(&oldCuts);
            }
            std::set<std::vector<int>> keys;for(const auto& c:existing){work.check();if(c.family==CutFamily::Rcc)keys.insert(c.customers);}
            result.statistics.generated=proposed.size();
            for(auto& set:proposed) {
                work.check();std::sort(set.begin(),set.end());
                if(set.empty()||set.front()<1||set.back()>static_cast<int>(n)||std::adjacent_find(set.begin(),set.end())!=set.end())
                    throw std::runtime_error("CVRPSEP returned invalid customer set");
                if(!keys.insert(set).second){++result.statistics.duplicates;continue;}
                std::vector<double> q;for(int i:set){work.check();q.push_back(demands[i-1]);}
                CutDefinition cut{0,CutFamily::Rcc,set,internalRhs(q,capacity)};
                long double lhs=0;
                for(const auto& col:columns) {
                    // projectFlows has already validated every vertex and weight.
                    if(col.weight==0) {
                        if(!col.customers.empty())work.charge(col.customers.size()-1);
                        continue;
                    }
                    int count=0;for(std::size_t j=1;j<col.customers.size();++j){work.check();if(internalConnection(cut,col.customers[j-1],col.customers[j]))++count;}
                    lhs+=static_cast<long double>(col.weight)*count;
                }
                const double violation=static_cast<double>(lhs-cut.rhs);
                if(!std::isfinite(violation))throw std::runtime_error("nonfinite RCC violation");
                if(violation>options.violationTolerance)result.candidates.push_back({std::move(set),cut.rhs,violation});
                else ++result.statistics.rejected;
            }
            std::sort(result.candidates.begin(),result.candidates.end(),[](const auto& a,const auto& b){return a.violation!=b.violation?a.violation>b.violation:a.customers<b.customers;});
            const auto limit=std::min(options.maxNewCuts,options.maxActiveCuts-active);
            if(result.candidates.size()>limit)result.candidates.resize(limit);
            work.check();result.status=SeparationStatus::Complete;
            result.message="RCC candidate search complete; not a proof that no other cuts exist";
        }
    } catch(const SeparationStop& stop) {result.status=stop.status;result.candidates.clear();if(result.message.empty())result.message="RCC separation cancelled; entire batch discarded";}
      catch(const std::bad_alloc&) {result.status=SeparationStatus::ResourceLimit;result.candidates.clear();result.message="RCC allocation/working-memory limit";}
      catch(const std::exception& e) {result.status=SeparationStatus::Error;result.candidates.clear();result.message=e.what();}
    result.statistics.work=work.used;result.statistics.accepted=result.candidates.size();
    result.statistics.libraryPolls=memory.polls;result.statistics.libraryAllocations=memory.allocations;
    result.statistics.libraryPeakBytes=memory.peakBytes;result.statistics.libraryLiveBlocks=memory.liveBlocks;
    result.statistics.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();
    return result;
}
}
