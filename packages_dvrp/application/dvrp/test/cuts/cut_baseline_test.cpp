// Compiled unchanged against frozen 757c535 and the current tree. No C3 API dependency.
#include "../ng/ng_oracle.hpp"
#include "bp_controller.hpp"
#include <iostream>
using namespace NgOracle;
int main(){try{
    std::mt19937 rng(20261118);std::size_t count=0;
    for(int trial=0;trial<100;++trial){auto s=randomStage(rng,trial);auto all=enumerateStage(s);auto mip=solveFullMip(all);
        for(auto strategy:strategies)for(auto backend:{PricingBackend::PlainLabeling,PricingBackend::BucketGraph})for(bool ng:{false,true}) {
            BpOptions o(strategy,backend);o.nodeCg.ng.enabled=ng;o.nodeCg.ng.initialSize=1+trial%2;
            const auto r=DVRP_BpController{}.solve(s,o);
            if(mip.solution.status==SolveStatus::Infeasible)check(r.status==BpStatus::Infeasible,r.message);
            else{check(r.status==BpStatus::Optimal && r.upperBound && r.lowerBound && r.incumbent,r.message);
                close(*r.upperBound,*mip.routeCost);check(*r.lowerBound<=*mip.routeCost+1e-7,"invalid baseline bound");auditRoutes(all,r.incumbent->routes,*mip.routeCost);}
            std::cout<<"CASE "<<trial<<' '<<int(strategy)<<' '<<int(backend)<<' '<<ng<<' '<<bpStatusName(r.status)<<' '<<std::setprecision(16)<<r.upperBound.value_or(-1)<<'\n';++count;
        }
    }
    check(count==1600,"matrix incomplete");std::cout<<"PASS baseline "<<count<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
