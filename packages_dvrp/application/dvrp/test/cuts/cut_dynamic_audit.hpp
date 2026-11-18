#pragma once
// Reuses the independent physical replay oracle from test/root_cg/cg_data_test.cpp.
#include "cut_test_support.hpp"
#include "simulation_controller.hpp"
namespace CutTest {
// Independent physical-route replay, not the production VisitSchedule or distance settlement.
inline void auditDynamic(const std::vector<std::vector<double>>& input,double capacity,const SimulationResult& result) {
    struct Leg {int customer;double depart,arrive,complete,length;};
    std::map<int,std::vector<Leg>> plans;int nextVehicle=1;double actual=0;
    std::map<int,std::vector<double>> rows;for(const auto& row:input)rows.emplace(int(row[0]),row);
    for(std::size_t i=0;i<result.stages.size();++i) {
        const auto& record=result.stages[i];check(record.executed,"unexecuted result in successful dynamic run");
        const auto& s=record.problem;std::map<int,int> coverage,external;
        for(const auto& c:s.customers)coverage[c.id]=0;
        for(const auto& k:s.externalStarts)external[k.startKey]=0;
        double stageCost=0;
        for(const auto& route:record.solution.routes) {
            auto k=s.originStart;int vehicle=route.startKey;
            if(vehicle){auto it=std::find_if(s.externalStarts.begin(),s.externalStarts.end(),[&](const auto& x){return x.startKey==vehicle;});
                check(it!=s.externalStarts.end(),"unknown external in dynamic audit");k=*it;++external.at(vehicle);
                auto& plan=plans.at(vehicle);const auto anchor=std::find_if(plan.begin(),plan.end(),[&](const auto& l){return l.customer==k.locationCustomerId;});
                check(anchor!=plan.end(),"external anchor missing from previous physical plan");close(anchor->complete,k.startTime,"commitment completion changed");
                plan.erase(anchor+1,plan.end());
            } else vehicle=nextVehicle++;
            auto& plan=plans[vehicle];Location pos=k.location;double time=k.startTime,load=0,cost=0;
            std::set<int> visited;
            for(int id:route.customerSequence){check(visited.insert(id).second,"duplicate in executed route");++coverage.at(id);
                const auto& row=rows.at(id);check(row[7]<=s.currentTime,"served undisclosed customer");
                Location destination{row[1],row[2]};const double length=NgOracle::distance(pos,destination);
                const double arrive=time+length,begin=std::max(arrive,row[4]);load+=row[3];
                check(begin<=row[5]+1e-6&&load<=k.remainingCapacity+1e-6,"dynamic resource audit");
                plan.push_back({id,time,arrive,begin+row[6],length});time=begin+row[6];pos=destination;cost+=length;
            }
            const double length=NgOracle::distance(pos,s.returnDepot.location);
            check(time+length<=s.returnDepot.deadline+1e-6,"late return");plan.push_back({0,time,time+length,time+length,length});
            stageCost+=cost+length;
        }
        for(auto [id,n]:coverage)check(n==1,"dynamic customer coverage");for(auto [id,n]:external)check(n==1,"dynamic external coverage");
        close(stageCost,record.routeCost,"stage cost from independent arcs");
        double until=i+1<result.stages.size()?result.stages[i+1].problem.currentTime:0;
        if(i+1==result.stages.size())for(const auto& [id,plan]:plans)until=std::max(until,plan.back().arrive);
        double increment=0;
        for(const auto& [id,plan]:plans)for(const auto& l:plan)if(l.arrive>l.depart)
            increment+=l.length*std::max(0.,std::min(until,l.arrive)-std::max(s.currentTime,l.depart))/(l.arrive-l.depart);
        close(increment,record.actualDistanceToNextEvent,"independent event interval travel");actual+=increment;
    }
    std::map<int,int> served;
    for(const auto& [id,plan]:plans){double load=0;for(const auto& l:plan)if(l.customer){++served[l.customer];load+=rows.at(l.customer)[3];}
        check(load<=capacity+1e-6,"physical vehicle capacity across replanning");}
    for(const auto& [id,row]:rows)if(id)check(served[id]==1,"physical customer served twice/missing");
    close(actual,result.finalState.cumulativeActualDistance,"physical trajectory total");
}

}
