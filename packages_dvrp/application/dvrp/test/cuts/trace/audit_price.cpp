/* RouteOpt DVRP, GPL-3.0. Test-only EXACT pricing on one frozen root domain. */
#include "pricing_controller.hpp"
#include "cut_controller.hpp"
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace RouteOpt::Application::DVRP;

namespace {
void check(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}

std::shared_ptr<const NgState> domain(const char* file) {
    std::ifstream in(file);
    in.exceptions(std::ios::failbit|std::ios::badbit);
    StageProblem stage;
    stage.instanceName="frozen";
    int n,m;
    auto ng=std::make_shared<NgState>();
    in >> stage.stageId >> stage.currentTime >> stage.returnDepot.deadline >> n >> m >> ng->revision;
    check(n>0 && n<RouteOpt::MAX_NUM_CUSTOMERS && m>0,"bad stage size");
    auto start=[&](StartSpec& k,StartKind kind) {
        in >> k.startKey >> k.locationCustomerId >> k.location.x >> k.location.y >> k.startTime >> k.remainingCapacity;
        k.kind=kind;
    };
    start(stage.originStart,StartKind::Origin);
    stage.returnDepot.location=stage.originStart.location;
    stage.externalStarts.resize(m);
    for (auto& k:stage.externalStarts) start(k,StartKind::External);
    ng->neighborhoods.resize(n+1);
    for (int i=1;i<=n;++i) {
        auto& v=stage.customers.emplace_back();
        std::string bits;
        in >> v.id >> v.location.x >> v.location.y >> v.demand >> v.readyTime >> v.dueDate >> v.serviceTime >> bits;
        check(bits.size()==std::size_t(n) && bits.find_first_not_of("01")==std::string::npos,"bad ng mask");
        for (int j=1;j<=n;++j) if (bits[j-1]=='1') ng->neighborhoods[i].set(j);
    }
    ng->data=std::make_shared<StageData>(stage);
    validateNgState(*ng,*ng->data);
    return ng;
}

RmpDuals prices(const std::shared_ptr<const NgState>& ng) {
    std::cin.exceptions(std::ios::failbit|std::ios::badbit);
    auto data=ng->data;
    auto cuts=std::make_shared<CutState>();
    cuts->data=data;
    cuts->revision=1;
    RmpDuals d;
    d.stageId=data->stage.stageId;
    d.phase=RmpPhase::Cost;
    d.modelRevision=1;
    d.ng=ng;
    d.stamp={1,ng->revision,cuts->revision};
    for (const auto& i:data->stage.customers) std::cin >> d.customers[i.id];
    for (const auto& k:data->stage.externalStarts) std::cin >> d.externalStarts[k.startKey];
    int count;
    std::cin >> count;
    check(count>0 && count<2048,"invalid cut count");
    for (int i=1;i<=count;++i) {
        auto& c=cuts->definitions.emplace_back();
        c.id=i;
        c.family=RouteOpt::Cuts::CutFamily::LmSrc;
        int b,m;
        std::cin >> d.cutDuals[c.id] >> c.denominator >> c.rhs >> b >> m;
        check(b>=1 && m>=0 && b+m<=5,"bad base size");
        for (int j=0;j<b;++j) {
            int key,w;
            std::cin >> key >> w;
            c.customers.push_back(data->index.at(key));
            c.multipliers.push_back(w);
        }
        for (int j=0;j<m;++j) {
            int key,w;
            std::cin >> key >> w;
            check(c.vehicleWeights.emplace(key,w).second,"duplicate vehicle");
        }
        for (const auto& [key,dist]:data->sourceDistances) {
            int size;
            std::cin >> size;
            check(size>=b && size<=data->n(),"bad memory size");
            auto& memory=c.byStart[key].memory;
            for (int j=0;j<size;++j) {
                int id;
                std::cin >> id;
                memory.push_back(data->index.at(id));
            }
        }
    }
    d.cuts=cuts;
    validateCutState(*cuts,*data);
    return d;
}

void record(const char* tag,const PricedRoute& r) {
    std::cout << tag << ' ' << r.route.startKey << ' ' << r.cost << ' ' << r.reducedCost;
    for (int i:r.route.customerSequence) std::cout << ' ' << i;
    std::cout << '\n';
}
}

int main(int argc,char** argv) try {
    check(argc==3,"expected root.txt.domain and forward or both");
    const auto ng=domain(argv[1]);
    const auto d=prices(ng);
    DVRP_PricingController pricer(ng->data);
    pricer.bindNg(ng);
    pricer.bindCuts(d.cuts);
    PricingOptions o;
    const std::string direction=argv[2];
    check(direction=="forward" || direction=="both","unknown direction");
    o.level=PricingLevel::Exact;
    o.backend=PricingBackend::BucketGraph;
    o.direction=direction=="both"?PricingDirection::Bidirectional:PricingDirection::Forward;
    o.maxNegativeRoutesPerStart=20;
    o.maxLabels=300000;
    o.timeLimitSeconds=30;
    o.bidirectionalBucketBounds=direction=="both";
    o.safeArcs.enabled=false;
    const auto result=pricer.price(d,o);
    if (result.status!=PricingStatus::Complete) throw std::runtime_error(result.message);
    check(!result.heuristicOnly && result.level==PricingLevel::Exact && result.direction==o.direction
          && result.starts.size()==ng->data->sourceDistances.size(),"partial pricing");
    std::cout << std::setprecision(17);
    for (const auto& k:result.starts) {
        if (!k.hasFeasibleRoute) {
            check(!k.minimumReducedCost && !k.bestRoute,"inconsistent infeasible start");
            std::cout << "EMPTY " << k.startKey << '\n';
        } else {
            check(k.bestRoute && k.minimumReducedCost && k.startKey==k.bestRoute->route.startKey &&
                  std::abs(*k.minimumReducedCost-k.bestRoute->reducedCost)<1e-7,"missing minimum");
            record("BEST",*k.bestRoute);
        }
    }
    for (const auto& r:result.candidates) record("ADD",r);
    std::cout << "EXACT " << result.statistics.generatedLabels << '\n';
    return 0;
} catch(const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
