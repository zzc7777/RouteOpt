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
