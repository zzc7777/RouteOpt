/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation: generateR1C1/generateR1C3 (rank1_cuts_generator.cpp),
 * helper_rank1_node_based_memory.cpp, and update_rc.cpp.
 * Keeps visit counts and positive-support connected triples; replaces the
 * original high-order/MIP memory search by Pecin (2017) Algorithm 2 for p=1/2.
 * No depot, solver, fixed-vehicle-count, arc-memory, or bidirectional assumptions. */
#include "lm_src_controller.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
namespace RouteOpt::Rank1Cuts {
namespace {
bool contains(const std::vector<int>& v,int i){return std::binary_search(v.begin(),v.end(),i);}
void require(bool ok,const char* why){if(!ok)throw std::invalid_argument(why);}
}
void validate(const Cuts::CutDefinition& c,int n) {
    auto canonical=[&](const auto& s){return !s.empty() && s.front()>=1 && s.back()<=n &&
        std::is_sorted(s.begin(),s.end()) && std::adjacent_find(s.begin(),s.end())==s.end();};
    require(c.family==Cuts::CutFamily::LmSrc && (c.customers.size()==1 || c.customers.size()==3),"lm-SRC needs a 1/3 customer base");
    require(c.numerator==1 && c.denominator==2 && c.rhs==int(c.customers.size()/2),"unsupported lm-SRC multipliers/RHS");
    require(canonical(c.customers) && canonical(c.memory) && std::includes(c.memory.begin(),c.memory.end(),c.customers.begin(),c.customers.end()),"invalid lm-SRC C/M");
}
bool advance(const Cuts::CutDefinition& c,unsigned char& residue,int j) {
    if(!contains(c.memory,j)){residue=0;return false;}
    if(!contains(c.customers,j))return false;
    residue^=1;return residue==0;
}
int coefficient(const Cuts::CutDefinition& c,std::span<const int> seq) {
    unsigned char residue=0;int value=0;
    for(int j:seq)if(advance(c,residue,j)) {
        if(value==std::numeric_limits<int>::max())throw std::overflow_error("lm coefficient overflow");++value;
    }
    return value;
}
std::vector<int> buildMemory(const std::vector<int>& base,const std::vector<int>& old,
    std::span<const Cuts::CutColumnView> columns,double tolerance,Cuts::SeparationWork& work) {
    std::set<int> memory(base.begin(),base.end());memory.insert(old.begin(),old.end());
    for(const auto& col:columns) {
        work.check();if(col.weight<=tolerance)continue;
        bool pending=false;std::vector<int> between;
        for(int i:col.customers) {
            work.check();if(contains(base,i)) {
                if(pending){memory.insert(between.begin(),between.end());between.clear();}pending=!pending;
            } else if(pending)between.push_back(i);
        }
    }
    return {memory.begin(),memory.end()};
}
Cuts::LmSrcSeparationResult separate(int n,std::span<const Cuts::CutColumnView> columns,
    std::span<const Cuts::CutDefinition> existing,const Cuts::LmSrcSeparationOptions& o,Cuts::SeparationWork& work) {
    using namespace Cuts;LmSrcSeparationResult result;const auto began=std::chrono::steady_clock::now();
    try {
        work.check();require(n>=0 && std::isfinite(o.violationTolerance) && o.violationTolerance>0 &&
            std::isfinite(o.supportTolerance) && o.supportTolerance>=0,"invalid lm separator options");
        if(!o.maxCandidates || !o.maxUpdates)throw SeparationStop{SeparationStatus::SoftLimit};
        std::map<std::vector<int>,const CutDefinition*> old;
        for(const auto& c:existing){work.check();if(c.family==CutFamily::LmSrc){validate(c,n);require(old.emplace(c.customers,&c).second,"duplicate lm base");}}
        std::vector<std::set<int>> neighbors(static_cast<std::size_t>(n)+1);
        for(const auto& col:columns) {
            work.check();require(std::isfinite(col.weight) && col.weight>=-1e-6,"invalid lm LP weight");
            int previous=0;for(int i:col.customers){work.check();require(i>=1 && i<=n,"non-customer in lm input");
                if(previous && previous!=i && col.weight>o.supportTolerance){neighbors[previous].insert(i);neighbors[i].insert(previous);}previous=i;}
        }
        auto less=[](const auto& a,const auto& b){return a.violation!=b.violation?a.violation>b.violation:
            a.definition.memory.size()!=b.definition.memory.size()?a.definition.memory.size()<b.definition.memory.size():a.definition.customers<b.definition.customers;};
        auto consider=[&](const std::vector<int>& base) {
            work.check();++result.statistics.generated;
            const auto it=old.find(base);const CutDefinition* prior=it==old.end()?nullptr:it->second;
            if(!prior && old.size()>=o.maxActiveCuts)return;
            long double full=0;
            for(const auto& col:columns){int count=0;for(int i:col.customers){work.check();count+=contains(base,i);}full+=static_cast<long double>(col.weight)*(count/2);}
            const int rhs=int(base.size()/2);if(full-rhs<=o.violationTolerance)return;
            CutDefinition cut{prior?prior->id:0,CutFamily::LmSrc,base,rhs,
                buildMemory(base,prior?prior->memory:std::vector<int>{},columns,o.supportTolerance,work)};
            if(cut.memory.size()>o.maxMemory || (prior && prior->memory==cut.memory)){++result.statistics.rejected;return;}
            long double lhs=0;for(const auto& col:columns){unsigned char residue=0;int count=0;
                for(int j:col.customers){work.check();count+=advance(cut,residue,j);}lhs+=static_cast<long double>(col.weight)*count;}
            const double violation=static_cast<double>(lhs-rhs);
            require(std::isfinite(violation),"nonfinite lm violation");
            if(violation<=o.violationTolerance){++result.statistics.rejected;return;}
            result.candidates.push_back({std::move(cut),violation});
            std::sort(result.candidates.begin(),result.candidates.end(),less);
            if(result.candidates.size()>o.maxCandidates)result.candidates.pop_back();
        };
        // Always revisit active bases: their memory may need strengthening even
        // if the current support graph no longer proposes that triple.
        for(const auto& [base,c]:old)consider(base);
        for(int i=1;i<=n;++i) {work.check();if(!old.contains({i}))consider({i});}
        for(int i=1;i<=n;++i)for(int j=i+1;j<=n;++j)for(int k=j+1;k<=n;++k) {
            work.check();if(old.contains({i,j,k}))continue;
            const int edges=int(neighbors[i].contains(j))+int(neighbors[i].contains(k))+int(neighbors[j].contains(k));
            if(n<=5 || edges>=2)consider({i,j,k});
        }
        std::vector<LmSrcCandidate> chosen;std::size_t active=old.size();
        for(auto& c:result.candidates) {work.check();if(chosen.size()==o.maxUpdates)break;
            if(!c.definition.id){if(active>=o.maxActiveCuts)continue;++active;}chosen.push_back(std::move(c));}
        result.candidates=std::move(chosen);work.check();result.status=SeparationStatus::Complete;
        result.message="lm-SRC heuristic complete; not a proof of no other violated cuts";
    }catch(const SeparationStop& e){result.status=e.status;result.message="lm-SRC work interrupted; batch discarded";}
     catch(const std::bad_alloc&){result.status=SeparationStatus::ResourceLimit;result.message="lm-SRC allocation failed";}
     catch(const std::exception& e){result.status=SeparationStatus::Error;result.message=e.what();}
    if(result.status!=SeparationStatus::Complete)result.candidates.clear();
    result.statistics.work=work.used;result.statistics.accepted=result.candidates.size();
    result.statistics.seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();return result;
}
}
