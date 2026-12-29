// Process counters for the isolated single-thread replay. Not in production builds.
#pragma once
#include "pricing_internal.hpp"
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <vector>
namespace RouteOpt::Application::DVRP::Trace {
// Hold both labels fixed. Only replay the last compensation test, without
// feeding any alternative decision back into the search.
struct PenaltyTest {
    std::size_t alone{},needed{};
};
struct Side {
    std::size_t retained{},customers{},sum{},nonempty{},peak{};
    std::size_t qualified{},blocked{},success{};
    std::vector<PenaltyTest> tests;
    void explain(const PricingDetail::LmPlan& plan,const PricingDetail::SearchWorkspace& m,
                 const PricingDetail::Label& a,const PricingDetail::Label& b) {
        static const bool enabled=std::getenv("DVRP_TRACE_VETO")!=nullptr;
        if(!enabled)return;
        const auto& v=plan.vertices.at(a.vertex);
        if(tests.empty())tests.resize(plan.rules.size());
        auto applies=[&](auto offset){
            return !b.lmCount || m.lmStates[a.lmState+offset]>m.lmStates[b.lmState+offset];
        };
        for(std::size_t i=0;i<a.lmCount;++i) {
            const auto off=m.lmActive[a.lmBegin+i];
            if(!applies(off))continue;
            auto& counters=tests.at(v.global[off]);
            counters.alone+=a.rc+v.penalties[off]>b.rc;
            double value=a.rc;
            for(std::size_t j=0;j<a.lmCount;++j) {
                const auto other=m.lmActive[a.lmBegin+j];
                if(i!=j && applies(other))value+=v.penalties[other];
            }
            counters.needed+=value<=b.rc;
        }
    }
    void keep(const PricingDetail::Label& l) {
        ++retained;
        if(!l.visits)return; // Sources can have nonzero residues. Never count them as customers.
        ++customers;
        sum+=l.lmCount;
        nonempty+=l.lmCount!=0;
        if(peak<l.lmCount)peak=l.lmCount;
    }
    bool yes(){++success;return true;}
    void emit(std::ostream& out) const {
        out<<','<<retained<<','<<customers<<','<<sum<<','<<nonempty<<','<<peak
           <<','<<qualified<<','<<blocked<<','<<success;
    }
};
struct Counters {
    Side fw,bw;
    std::size_t groups{},physical{},active{},direct{};
};
inline thread_local Counters t;
inline std::size_t begin() {
    static thread_local std::size_t n{};
    t={};return ++n;
}
inline void finish(std::size_t call,const PricingResult& r,std::size_t starts) {
    static std::ofstream out(std::getenv("DVRP_TRACE_CALLS"));
    if(!out)throw std::runtime_error("diagnostic call log unavailable");
    if(out.tellp()==0) {
        out<<"call,stage,node,revision,level,cost,bi,status,starts,active,generated,checks,groups,physical,launched,reused,joins,suffix_tests,feasible_joins";
        for(auto side:{"f","b"})for(auto name:{"retained","customers","sum","nonempty","peak","qualified","blocked","success"})
            out<<','<<side<<'_'<<name;
        out<<'\n';
    }
    auto& s=r.statistics;
    if(s.safeArcFallbacks)throw std::runtime_error("nested safe arc retry not supported by trace");
    out<<call<<','<<r.stageId<<','<<r.context.nodeId<<','<<r.modelRevision<<','
       <<(r.level==PricingLevel::Light?"light":r.level==PricingLevel::Heavy?"heavy":"exact")<<','
       <<(r.phase==RmpPhase::Cost)<<','<<(r.direction==PricingDirection::Bidirectional)<<','<<int(r.status)
       <<','<<starts<<','<<t.active<<','<<s.generatedLabels<<','<<s.dominanceChecks
       <<','<<t.groups<<','<<t.physical<<','<<s.backwardGroups<<','<<s.backwardReuseStarts
       <<','<<s.joinChecks<<','<<t.direct<<','<<s.feasibleJoins;
    t.fw.emit(out);t.bw.emit(out);out<<'\n';
    if(const auto* path=std::getenv("DVRP_TRACE_VETO")) {
        static std::ofstream detail(path);
        if(!detail)throw std::runtime_error("diagnostic veto log unavailable");
        if(detail.tellp()==0)detail<<"call,slot,side,alone,needed\n";
        for(const auto* side:{&t.fw,&t.bw})
            for(std::size_t i=0;i<side->tests.size();++i) {
                const auto& v=side->tests[i];
                detail<<call<<','<<i<<','<<(side==&t.fw?'f':'b')<<','<<v.alone<<','<<v.needed<<'\n';
            }
    }
}
}
