// Test-only fixed-column experiment. No mixed cut enters production CG/pricing.
// RouteOpt GPL-3.0.
#include "root_cg_controller.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace RouteOpt::Application::DVRP;

int main(int argc, char** argv) {
    try {
        if (argc != 8) throw std::invalid_argument("stage output seconds maxLabels plain|bucket forward|bidirectional ngSize");
        std::ifstream in(argv[1]);
        StageProblem s; s.stageId=1; s.instanceName="mixed-src-test";
        std::size_t n{}, k{};
        in >> n >> k >> s.currentTime >> s.fixedCostAfterTau;
        in >> s.returnDepot.location.x >> s.returnDepot.location.y >> s.returnDepot.deadline;
        auto readStart=[&](StartKind kind) {
            StartSpec t; t.kind=kind;
            in >> t.startKey >> t.locationCustomerId >> t.location.x >> t.location.y >> t.startTime >> t.remainingCapacity;
            return t;
        };
        s.originStart=readStart(StartKind::Origin);
        for(std::size_t i=0;i<k;++i)s.externalStarts.push_back(readStart(StartKind::External));
        for(std::size_t i=0;i<n;++i){StageCustomer c;
            in >> c.id >> c.location.x >> c.location.y >> c.demand >> c.readyTime >> c.dueDate >> c.serviceTime;
            s.customers.push_back(c);
        }
        if(!in || n>100 || k>30)throw std::invalid_argument("invalid test stage");
        const std::string backend=argv[5], direction=argv[6];
        if(backend!="plain"&&backend!="bucket")throw std::invalid_argument("backend");
        if(direction!="forward"&&direction!="bidirectional")throw std::invalid_argument("direction");
        RootCgOptions o(backend=="plain"?PricingBackend::PlainLabeling:PricingBackend::BucketGraph);
        o.timeLimitSeconds=std::stod(argv[3]);
        o.pricing.timeLimitSeconds=o.rmp.timeLimitSeconds=o.timeLimitSeconds;
        o.pricing.maxLabels=std::stoull(argv[4]);
        o.pricing.direction=direction=="forward"?PricingDirection::Forward:PricingDirection::Bidirectional;
        o.pricing.maxNegativeRoutesPerStart=16;
        const int ng=std::stoi(argv[7]);o.ng.enabled=ng>0;if(ng>0)o.ng.initialSize=ng;
        o.useHeuristicPricing=true; // Existing algorithms only; no cuts in exported baseline.
        const auto r=DVRP_RootCgController{}.solve(s,BranchContext{0,BranchStrategy::StartDirectedArc,{}},o);
        std::cerr<<r.message<<'\n';
        const char* status="Error";
        switch(r.status){
            case RootCgStatus::LpConverged:status="LpConverged";break;
            case RootCgStatus::LpInfeasible:status="LpInfeasible";break;
            case RootCgStatus::TimeLimit:status="TimeLimit";break;
            case RootCgStatus::ResourceLimit:status="ResourceLimit";break;
            case RootCgStatus::IterationLimit:status="IterationLimit";break;
            case RootCgStatus::NumericalUnresolved:status="NumericalUnresolved";break;
            default:break;
        }
        std::ofstream out(argv[2]);out<<std::setprecision(17);
        out<<"{\"status\":\""<<status<<"\",\"seconds\":"<<r.seconds<<",\"iterations\":"<<r.iterations.size();
        bool usable=r.snapshot&&r.snapshot->lp.status==RmpLpStatus::OptimalRmp&&
            r.snapshot->lp.phase==RmpPhase::Cost&&r.snapshot->lp.artificialSum&&*r.snapshot->lp.artificialSum<=1e-7;
        out<<",\"costSnapshot\":"<<(usable?"true":"false")<<",\"objective\":";
        if(usable)out<<*r.snapshot->lp.objective;else out<<"null";
        out<<",\"certifiedBaselineLowerBound\":";
        if(usable&&r.status==RootCgStatus::LpConverged&&r.snapshot->bound)out<<r.snapshot->bound->lowerBound;
        else out<<"null";
        out<<",\"columns\":[";
        if(usable){bool first=true;for(const auto& c:r.snapshot->columns){
            if(!first)out<<',';first=false;
            out<<"{\"start\":"<<c.route.startKey<<",\"cost\":"<<c.cost<<",\"lambda\":"<<r.snapshot->lp.lambda.at(c.id)<<",\"seq\":[";
            for(std::size_t j=0;j<c.route.customerSequence.size();++j){if(j)out<<',';out<<c.route.customerSequence[j];}
            out<<"]}";
        }}
        out<<"]}\n";out.close();if(!out)throw std::runtime_error("snapshot write failed");
        std::cout<<status<<" columns="<<(usable?r.snapshot->columns.size():0)<<'\n';
        return r.status==RootCgStatus::Error?1:0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
