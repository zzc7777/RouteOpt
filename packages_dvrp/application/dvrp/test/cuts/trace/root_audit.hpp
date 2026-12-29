/* RouteOpt DVRP, GPL-3.0. Included by the isolated root-audit build only. */
#pragma once
#include "cut_data.hpp"
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace RouteOpt::RootAudit {
// Single-threaded replay. Separate on an owned immutable copy only AFTER the BP call.
inline std::function<void()> replay;
inline std::ostream* recording{};
inline std::ostringstream history;

inline void list(std::ostream& out, const std::vector<int>& ids) {
    out << '[';
    for (std::size_t j=0; j<ids.size(); ++j) out << (j ? "," : "") << ids[j];
    out << ']';
}
inline void row(std::ostream& out, const char* kind, const Cuts::CutDefinition& c, double v=0) {
    if (!c.mixed() || c.family!=Cuts::CutFamily::LmSrc)
        throw std::runtime_error("root audit requires a pure mixed stage");
    out << kind << " id=" << c.id << " q=" << c.denominator << " rhs=" << c.rhs << " c=";
    list(out,c.customers);
    out << " w=";
    list(out,c.multipliers);
    out << " v=" << v;
    for (const auto& [k,w]:c.vehicleWeights) out << " k" << k << '=' << w;
    for (const auto& [k,m]:c.byStart) {
        if (m.memoryMode!=Cuts::LmMemoryMode::Node) throw std::runtime_error("expected node memory");
        out << " m" << k << '=';
        list(out,m.memory);
    }
    out << '\n';
}
inline void inspect(const std::vector<int>& base, int d) {
    if (!recording) return;
    *recording << "VISIT d=" << d << " c=";
    list(*recording,base);
    *recording << '\n';
}
inline void winners(const std::vector<Cuts::LmSrcCandidate>& rows) {
    if (recording) for (const auto& r:rows) row(*recording,"WIN",r.definition,r.violation);
}
template<class Data, class Input, class Separate>
void freeze(Data data, Input round, const Cuts::LmSrcSeparationOptions& opts, double bound,
            std::size_t calls, std::size_t rounds, std::size_t atStop, const char* stop, Separate separate) {
    if (replay) throw std::runtime_error("ambiguous terminal root snapshot");
    replay=[=] {
        const auto& lp=round->lp;
        if (lp.softBoxActive || lp.relaxCapacity || !lp.context.decisions.empty() ||
            !lp.objective || !lp.artificialSum || *lp.artificialSum!=0 || !opts.mixedOnly || !opts.mixedR1c)
            throw std::runtime_error("unexpected root domain for audit");
        const auto* file=std::getenv("DVRP_TRACE_ROOT");
        if (!file || !*file) throw std::runtime_error("missing DVRP_TRACE_ROOT");
        std::ofstream out(file);
        out.exceptions(std::ios::failbit|std::ios::badbit);
        out << std::setprecision(17) << "ROOT stage=" << lp.stageId << " model=" << lp.modelRevision
            << " revision=" << lp.stamp.cutRevision << " ng=" << lp.stamp.ngRevision
            << " lp=" << *lp.objective << " priced=" << bound << " calls=" << calls
            << " rounds=" << rounds << " separated=" << atStop << " stop=" << stop
            << " cols=" << round->columns.size() << " active=" << (lp.cuts ? lp.cuts->definitions.size() : 0)
            << " pairs=" << opts.mixedPairsPerStart << " beam=" << opts.mixedBeamWidth
            << " quota=" << opts.mixedMaxUpdates << " max_base=" << opts.maxBaseSize
            << " compact=" << opts.mixedCompact << " tolerance=" << opts.violationTolerance << " ids=";
        std::vector<int> ids;
        for (const auto& i:data->stage.customers) ids.push_back(i.id);
        list(out,ids);
        out << '\n' << history.str();
        for (const auto& col:round->columns) {
            out << "COL j=" << col.id << " x=" << lp.lambda.at(col.id) << " cost=" << col.cost
                << " start=" << col.route.startKey << " path=";
            list(out,col.route.customerSequence);
            out << '\n';
        }
        if (lp.cuts) for (const auto& c:lp.cuts->definitions) row(out,"ACTIVE",c);
        recording=&out;
        const auto batch=separate(data,round,opts);
        recording=nullptr;
        if (batch.status!=Cuts::SeparationStatus::Complete)
            throw std::runtime_error("incomplete shadow separation: "+batch.message);
        for (const auto& c:batch.candidates) row(out,"PICK",c.definition,c.violation);
        const auto& stats=batch.statistics;
        out << "END seeds=" << stats.mixedSeeds << " eval=" << stats.mixedEvaluations
            << " wins=" << stats.mixedViolated << " accepted=" << batch.candidates.size()
            << " memory_rejected=" << stats.memoryRejected << " quota_rejected=" << stats.stateQuotaRejected << '\n';
        out.close();
        if (!lp.ng) throw std::runtime_error("this audit expects a frozen ng domain");
        std::ofstream domain(std::string(file)+".domain");
        domain.exceptions(std::ios::failbit|std::ios::badbit);
        const auto& s=data->stage;
        domain << std::setprecision(17) << s.stageId << ' ' << s.currentTime << ' ' << s.returnDepot.deadline
               << ' ' << s.customers.size() << ' ' << s.externalStarts.size() << ' ' << lp.ng->revision << '\n';
        auto start=[&](const auto& k) {
            domain << k.startKey << ' ' << k.locationCustomerId << ' ' << k.location.x << ' '
                   << k.location.y << ' ' << k.startTime << ' ' << k.remainingCapacity << '\n';
        };
        start(s.originStart);
        for (const auto& k:s.externalStarts) start(k);
        for (const auto& i:s.customers) {
            domain << i.id << ' ' << i.location.x << ' ' << i.location.y << ' ' << i.demand << ' '
                   << i.readyTime << ' ' << i.dueDate << ' ' << i.serviceTime << ' ';
            const auto& mask=lp.ng->neighborhoods.at(data->index.at(i.id));
            for (int j=1;j<=data->n();++j) domain << (mask.test(j)?'1':'0');
            domain << '\n';
        }
        domain.close();
    };
}
inline void finish() {
    if (!replay) throw std::runtime_error("no terminal fully priced mixed root");
    replay();
    replay={};
}
}
