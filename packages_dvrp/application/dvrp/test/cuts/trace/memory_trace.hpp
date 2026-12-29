/* RouteOpt DVRP, GPL-3.0. Test-only trace for a serial pricing replay. */
#ifndef ROUTEOPT_DVRP_TEST_MEMORY_TRACE_HPP
#define ROUTEOPT_DVRP_TEST_MEMORY_TRACE_HPP

#include "pricing_internal.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace RouteOpt::Application::DVRP::Trace {
namespace MemoryDetail {
inline std::ofstream openTrace() {
    std::ofstream file;
    const char* name=std::getenv("DVRP_TRACE_MEMORY");
    if(!name || !*name)return file;
    const std::filesystem::path path(name);
    if(!path.is_absolute())throw std::invalid_argument("DVRP_TRACE_MEMORY requires an absolute CSV path");
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.imbue(std::locale::classic());
    file.open(path);
    file << std::setprecision(std::numeric_limits<double>::max_digits10)
         << "call,stage,cut_revision,cut_id,dual,mixed,base_customers,vehicles,denominator,by_start,"
            "start_keys,initial_residues,memory_sizes,extra_sizes,union_size,intersection_size,"
            "memory_groups,group_ids,plan_groups,plan_ids,arc_sizes,memory_modes\n";
    return file;
}

template<class T> std::string list(const std::vector<T>& values) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    for(std::size_t i=0;i<values.size();++i) {
        if(i)out << '|';
        out << values[i];
    }
    return out.str();
}

struct Fields {
    std::string beforePlans,afterPlans;
};

// Capture the exact customer slots compiled by LmPlan. Source slot 0 and the
// return depot are excluded. For arcs this measures C union arc endpoints,
// not the number of remembered edges, which has its own field.
inline Fields describe(const Cuts::CutDefinition& cut,const std::vector<int>& keys,
                       const PricingDetail::RoundCosts& costs,std::size_t slot) {
    std::vector<std::size_t> coverage(costs.stride),sizes,extras,groups,arcs;
    std::vector<int> representatives,residues;
    std::vector<char> modes;
    for(int key:keys) {
        const auto& plan=costs.planFor(key);
        const bool arc=plan.rules.at(slot).arc;
        const auto* local=cut.byStart.empty()?nullptr:&cut.byStart.at(key);
        modes.push_back(arc?'A':'N');
        arcs.push_back((local?local->arcMemory:cut.arcMemory).size());
        // Work seeds this numerator only at the actual forward source.
        residues.push_back(cut.initialNumerator(key));
        std::size_t size=0;
        for(std::size_t j=1;j+1<plan.vertices.size();++j) {
            if(plan.vertices[j].local.at(slot)==PricingDetail::LmPlan::absent)continue;
            ++size;
            ++coverage[j];
        }
        sizes.push_back(size);
        extras.push_back(size-cut.customers.size());
        // Equality includes node/arc mode and the full transition, not just
        // cardinality or the customer footprint. Residues do not split plans.
        const auto match=std::find_if(representatives.begin(),representatives.end(),
            [&](int other){return !local || *local==cut.byStart.at(other);});
        groups.push_back(static_cast<std::size_t>(match-representatives.begin()));
        if(match==representatives.end())representatives.push_back(key);
    }
    const auto united=std::count_if(coverage.begin(),coverage.end(),[](auto n){return n!=0;});
    const auto common=std::count(coverage.begin(),coverage.end(),keys.size());
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << cut.mixed() << ',' << cut.customers.size() << ',' << cut.vehicleWeights.size()
        << ',' << cut.denominator << ',' << !cut.byStart.empty() << ',' << list(keys)
        << ',' << list(residues) << ',' << list(sizes) << ',' << list(extras)
        << ',' << united << ',' << common << ',' << representatives.size() << ',' << list(groups);
    return {out.str(),list(arcs)+','+list(modes)};
}
} // namespace MemoryDetail

// Call once immediately after successful construction of RoundCosts. A call
// without active rank-1 rules has no rows here. Join to the full call log by ID.
inline void traceMemory(std::size_t call,const PricingDetail::PreparedStage& data,
                        const RmpDuals& duals,const PricingDetail::RoundCosts& costs) {
    static auto file=MemoryDetail::openTrace();
    if(!file.is_open() || costs.rank1.rules.empty())return;
    // Cache only immutable cut data for the current snapshot. Weak ownership
    // prevents retaining old solver state or confusing recycled addresses.
    static std::weak_ptr<const CutState> previous;
    static std::vector<MemoryDetail::Fields> fields;
    static std::vector<int> keys;
    if(previous.lock()!=data.cuts) {
        fields.assign(data.cuts->definitions.size(),MemoryDetail::Fields{});
        keys={data.stage.originStart.startKey};
        for(const auto& start:data.stage.externalStarts)keys.push_back(start.startKey);
        previous=data.cuts;
    }
    // Plan IDs are joint over all active rules and can change with the duals.
    // Additional branch/resource conditions may split the backward groups.
    std::vector<std::size_t> plans;
    for(int key:keys)plans.push_back(costs.planIndex.empty()?0:costs.planIndex.at(key));
    const auto planIds=MemoryDetail::list(plans);
    for(std::size_t slot=0;slot<costs.rank1.rules.size();++slot) {
        const auto index=costs.rank1.rules[slot].definition;
        const auto& cut=data.cuts->definitions.at(index);
        auto& row=fields.at(index);
        if(row.beforePlans.empty())row=MemoryDetail::describe(cut,keys,costs,slot);
        file << call << ',' << data.stage.stageId << ',' << data.cuts->revision << ','
             << cut.id << ',' << duals.cutDuals.at(cut.id) << ',' << row.beforePlans << ','
             << 1+costs.otherPlans.size() << ',' << planIds << ',' << row.afterPlans << '\n';
    }
}
} // namespace RouteOpt::Application::DVRP::Trace
#endif
