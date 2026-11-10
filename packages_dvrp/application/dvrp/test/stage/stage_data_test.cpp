#include "stage_data.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
void check(bool ok){if(!ok)throw std::runtime_error("stage contract mismatch");}
int main(){try{
    StageProblem s;s.stageId=7;s.currentTime=10;
    s.originStart={0,StartKind::Origin,0,{0,0},10,5};s.returnDepot={{0,0},100};
    s.customers={{41,{3,4},1,0,70,2},{9,{1,1},2,0,80,1}};
    s.externalStarts={{41,StartKind::External,100,{3,4},20,2},{6,StartKind::External,101,{3,4},25,0}};
    const StageData p(s);
    check(p.index.at(41)==1 && p.index.at(9)==2 && p.n()==2);
    check(p.distances[1][3]==5 && p.sourceDistances.at(0)[1]==5);
    check(p.sourceDistances.at(41)[1]==0 && p.stage.externalStarts[1].remainingCapacity==0);
    s.customers[0].location={30,40};const StageData changed(s);
    check(p.stage.customers[0].location.x==3 && changed.sourceDistances.at(0)[1]==50);
    for(int i=0;i<100;++i){Location a{double(i)/7,double(i)/3},b{-1,2};
        double dx=a.x-b.x,dy=a.y-b.y;
        check(routeOptDistance(a,b)==std::floor(10*(std::sqrt(static_cast<float>(dx*dx+dy*dy))+1e-6))/10);
    }
    s.customers[1].id=41;bool rejected=false;
    try{StageData bad(s);}catch(const std::invalid_argument&){rejected=true;}check(rejected);
    std::cout<<"stage ownership, identity, resources and distance checked\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
