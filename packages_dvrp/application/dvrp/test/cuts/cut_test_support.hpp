// Independent oracle: original customer IDs, std::set membership, no production RCC helper.
#pragma once
#include "../ng/ng_oracle.hpp"
#include "cut_controller.hpp"
#include "pricing_controller.hpp"
namespace CutTest {
using namespace NgOracle;
inline constexpr PricingBackend backends[]{PricingBackend::PlainLabeling,PricingBackend::BucketGraph};
using Sets=std::vector<std::vector<int>>;
inline int internal(const StageRoute& r,const std::vector<int>& set) {
    const std::set<int> members(set.begin(),set.end());int total=0;
    for(std::size_t j=1;j<r.customerSequence.size();++j)
        total+=members.contains(r.customerSequence[j-1]) && members.contains(r.customerSequence[j]);
    return total;
}
inline int rhs(const StageProblem& s,const std::vector<int>& set) {
    // Small-oracle guard permits exact small integer arithmetic independent of production ceil.
    check(s.originStart.remainingCapacity<=100,"oracle capacity guard");
    int demand=0;for(int id:set)for(const auto& c:s.customers)if(c.id==id)demand+=int(c.demand);
    int vehicles=0;while(vehicles*int(s.originStart.remainingCapacity)<demand)++vehicles;
    return int(set.size())-vehicles;
}
inline Sets allSets(const StageProblem& s) {
    check(s.customers.size()<=5,"cut oracle size guard");Sets out;
    for(unsigned mask=1;mask<(1u<<s.customers.size());++mask) {
        std::vector<int> ids;for(std::size_t j=0;j<s.customers.size();++j)if(mask&(1u<<j))ids.push_back(s.customers[j].id);
        out.push_back(ids);
    }
    return out;
}
inline double costRc(const EnumeratedRoute& r,const RmpDuals& d,const Sets& sets) {
    double result=NgOracle::rc(r,d);
    check(!d.cuts || sets.size()==d.cuts->definitions.size(),"oracle cut order mismatch");
    for(std::size_t j=0;j<sets.size();++j)result-=internal(r.route,sets[j])*d.cutDuals.at(d.cuts->definitions[j].id);
    return result;
}
// A second formulation: split at non-memory customers, then floor each block.
// No production cutCoefficient/advance/buildMemory or local ID map is called here.
inline int oracleCut(const StageRoute& r,const CutState& state,const RouteOpt::Cuts::CutDefinition& c) {
    if(!c.byStart.empty())return oracleCut(r,state,c.forStart(r.startKey));
    std::set<int> base,memory;
    for(int i:c.customers)base.insert(state.data->stage.customers.at(i-1).id);
    for(int i:c.memory)memory.insert(state.data->stage.customers.at(i-1).id);
    if(c.family==RouteOpt::Cuts::CutFamily::Rcc)return internal(r,{base.begin(),base.end()});
    std::map<int,int> weights;
    for(std::size_t j=0;j<c.customers.size();++j)
        weights[state.data->stage.customers.at(c.customers[j]-1).id]=c.multipliers.empty()?1:c.multipliers.at(j);
    int segment=0,total=0;
    if(auto vehicle=c.vehicleWeights.find(r.startKey);vehicle!=c.vehicleWeights.end())segment=vehicle->second;
    if(c.memoryMode==RouteOpt::Cuts::LmMemoryMode::Arc) {
        std::set<std::pair<int,int>> edges;
        for(auto [a,b]:c.arcMemory){a=state.data->stage.customers.at(a-1).id;b=state.data->stage.customers.at(b-1).id;
            edges.emplace(std::min(a,b),std::max(a,b));}
        bool first=true;int previous=0;
        for(int id:r.customerSequence) {
            if(!first && !edges.contains({std::min(previous,id),std::max(previous,id)})) {
                total+=segment/c.denominator;segment=0;
            }
            if(auto it=weights.find(id);it!=weights.end())segment+=it->second;
            previous=id;first=false;
        }
        return total+segment/c.denominator;
    }
    for(int id:r.customerSequence) {
        if(!memory.contains(id)){total+=segment/c.denominator;segment=0;}
        else if(auto it=weights.find(id);it!=weights.end())segment+=it->second;
    }
    return total+segment/c.denominator;
}
inline double mixedRc(const EnumeratedRoute& r,const RmpDuals& d) {
    double rc=NgOracle::rc(r,d);
    if(d.cuts)for(const auto& c:d.cuts->definitions)rc-=oracleCut(r.route,*d.cuts,c)*d.cutDuals.at(c.id);
    return rc;
}
inline std::vector<RouteOpt::Cuts::LmSrcSpec> lmSpecs(const StageProblem& s,int variant=0) {
    std::vector<RouteOpt::Cuts::LmSrcSpec> out;
    for(const auto& base:allSets(s))if(base.size()==1 || base.size()==3) {
        std::set<int> memory(base.begin(),base.end());
        for(std::size_t j=0;j<s.customers.size();++j)if((j+variant)%3==0)memory.insert(s.customers[j].id);
        out.push_back({base,{memory.begin(),memory.end()}});
    }
    return out;
}
inline std::vector<RouteOpt::Cuts::LmSrcSpec> rank1Specs(const StageProblem& s,int variant=0) {
    auto out=lmSpecs(s,variant);
    // Literal independent default table, not the production catalogue helper.
    const std::vector<std::pair<std::vector<int>,int>> plans{
        {{2,1,1,1},3},{{1,1,1,1,1},2},{{1,1,1,1,1},3},{{2,2,2,1,1},3},
        {{3,3,2,2,1},4},{{2,2,1,1,1},4},{{3,1,1,1,1},4},{{3,2,2,1,1},5}};
    for(const auto& set:allSets(s))for(auto [weights,d]:plans)if(set.size()==weights.size()) {
        std::rotate(weights.begin(),weights.begin()+variant%weights.size(),weights.end());
        std::vector<int> memory=set;
        if(variant%2){memory.clear();for(const auto& c:s.customers)memory.push_back(c.id);}
        out.push_back({set,memory,weights,d});
        if(set.size()==4){std::reverse(weights.begin(),weights.end());out.push_back({set,memory,weights,d});}
    }
    return out;
}
inline std::vector<EnumeratedRoute> universe(const StageProblem& s,const BranchContext& c,
    const std::shared_ptr<const NgState>& ng) {
    if(ng)return walks(*ng,c);
    auto all=enumerateStage(s);std::vector<EnumeratedRoute> out;
    for(const auto& r:all.routes())if(allowed(r.route,c))out.push_back(r);
    return out;
}
inline StageProblem fractional() {
    auto s=sample();s.externalStarts.clear();s.originStart.remainingCapacity=2;
    for(auto& c:s.customers)c.location={10,0};return s;
}
inline void save(const StageProblem& s,int trial,const std::string& why,unsigned seed=20261118) {
    // Save full data using the established oracle writer, plus this run's seed and diagnostic.
    saveFailure(s,trial);
    std::ofstream f("cut-failure-"+std::to_string(seed)+"-"+std::to_string(trial)+".txt");
    f<<"seed="<<seed<<" trial="<<trial<<"\n"<<why<<"\ninput=arc-variant-failure-20261111-"<<trial<<".txt\n";
}
}
