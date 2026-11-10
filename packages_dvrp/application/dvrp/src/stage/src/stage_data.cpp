/* Stage preparation extracted unchanged from DVRP pricing. RouteOpt GPL-3.0. */
#include "stage_data.hpp"
#include <cmath>
#include <set>
#include <limits>
#include <stdexcept>
namespace RouteOpt::Application::DVRP {
namespace {
void require(bool b,const std::string& why){if(!b)throw std::invalid_argument("DVRP stage: "+why);}
void finite(double v,const char* name){require(std::isfinite(v),std::string(name)+" must be finite");}
void location(Location p){finite(p.x,"x");finite(p.y,"y");}
double checked(double x){require(std::isfinite(x),"nonfinite distance");return x;}
}
    double routeOptDistance(Location from, Location to) {
        // Adapted from packages/application/cvrp/src/initial/src/initial_controller.cpp,
        // Copyright (c) 2025 Zhengzhong (Ricky) You, RouteOpt, GPL-3.0.
        constexpr double distanceTolerance = 1e-6; // original VRPTW_DISTANCE_TOLERANCE
        const double dx = from.x - to.x;
        const double dy = from.y - to.y;
        const double euclidean = std::sqrt(static_cast<float>(dx * dx + dy * dy));
        const double distance = std::floor(10 * (euclidean + distanceTolerance)) / 10;
        if(!std::isfinite(distance))throw std::invalid_argument("nonfinite arc distance");
        return distance;
    }

    StageData::StageData(const StageProblem& source, bool prepareResources) :stage(source) {
        const auto& s=stage;
        require(s.customers.size() < static_cast<std::size_t>(std::numeric_limits<int>::max()-2),"stage index capacity exceeded");
        finite(s.currentTime,"currentTime");finite(s.fixedCostAfterTau,"fixedCostAfterTau");
        finite(s.returnDepot.deadline,"deadline");location(s.returnDepot.location);
        require(s.currentTime>=0 && s.fixedCostAfterTau>=0 && s.returnDepot.deadline>=0,"negative time/cost/deadline");
        const auto& o=s.originStart;
        location(o.location);finite(o.startTime,"startTime");finite(o.remainingCapacity,"capacity");
        require(o.kind==StartKind::Origin && o.startKey==0 && o.locationCustomerId==0,"invalid origin");
        require(o.startTime==s.currentTime,"origin time differs from stage time");
        require(o.remainingCapacity>0 && std::floor(o.remainingCapacity)==o.remainingCapacity,"invalid origin capacity");
        require(o.location.x==s.returnDepot.location.x && o.location.y==s.returnDepot.location.y,"return location differs from origin");
        for(const auto& c:s.customers) {
            const int next=static_cast<int>(index.size())+1;
            require(c.id>0 && index.emplace(c.id,next).second,"invalid/duplicate customer ID");
            location(c.location);finite(c.demand,"demand");finite(c.readyTime,"readyTime");
            finite(c.dueDate,"dueDate");finite(c.serviceTime,"serviceTime");
            require(c.demand>=0 && c.demand<=o.remainingCapacity && std::floor(c.demand)==c.demand,"invalid demand");
            require(c.readyTime<=c.dueDate && c.serviceTime>=0,"invalid time window/service");
        }
        std::set<int> keys;
        for(const auto& k:s.externalStarts) {
            location(k.location);finite(k.startTime,"external time");finite(k.remainingCapacity,"remaining capacity");
            require(k.kind==StartKind::External && k.startKey>0 && keys.insert(k.startKey).second,"invalid/duplicate external key");
            require(k.locationCustomerId>0 && !index.contains(k.locationCustomerId),"invalid external anchor");
            require(k.startTime>=s.currentTime,"external time precedes stage");
            require(k.remainingCapacity>=0 && k.remainingCapacity<=o.remainingCapacity
                && std::floor(k.remainingCapacity)==k.remainingCapacity,"invalid remaining capacity");
        }
        // Standalone RMP preserves deferred arc validation and has no pricing size limit.
        if(!prepareResources)return;
        distances.assign(n()+2,std::vector<double>(n()+2));
        for(int i=1;i<=n();++i) {
            for(int j=1;j<=n();++j)
                distances[i][j]=checked(routeOptDistance(s.customers[i-1].location,s.customers[j-1].location));
            distances[i][n()+1]=checked(routeOptDistance(s.customers[i-1].location,s.returnDepot.location));
        }
        auto prepareSource=[&](const StartSpec& k) {
            auto& arcs=sourceDistances[k.startKey];arcs.resize(n()+2);
            for(int j=1;j<=n();++j) arcs[j]=routeOptDistance(k.location,s.customers[j-1].location);
            arcs.back()=routeOptDistance(k.location,s.returnDepot.location);
        };
        prepareSource(s.originStart);
        for(const auto& k:s.externalStarts)prepareSource(k);
        resourcesPrepared=true;
    }
}
