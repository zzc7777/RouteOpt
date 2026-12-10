/* Diagnostic replay of complete root pricing inputs. RouteOpt GPL-3.0.
 * Not an optimality oracle: use the independent tests for correctness. */
#include "pricing_controller.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
int main(int argc,char** argv) {
    try {
        if(argc<2||argc>3)throw std::invalid_argument("usage: dvrp_pricing_replay snapshot.txt [control]");
        std::ifstream f(argv[1]);std::string schema;int version{};f>>schema>>version;
        if(schema!="DVRP_REPLAY"||version!=1)throw std::invalid_argument("unknown replay format");
        StageProblem s;std::size_t n{},external{};
        f>>s.stageId>>std::quoted(s.instanceName)>>s.currentTime>>s.fixedCostAfterTau
         >>s.returnDepot.location.x>>s.returnDepot.location.y>>s.returnDepot.deadline>>n>>external;
        if(n>=RouteOpt::MAX_NUM_CUSTOMERS||external>10000)throw std::invalid_argument("replay size limit");
        auto readStart=[&](StartSpec& k){int kind{};f>>k.startKey>>kind>>k.locationCustomerId>>k.location.x>>k.location.y>>k.startTime>>k.remainingCapacity;k.kind=static_cast<StartKind>(kind);};
        readStart(s.originStart);s.customers.resize(n);s.externalStarts.resize(external);
        for(auto& c:s.customers)f>>c.id>>c.location.x>>c.location.y>>c.demand>>c.readyTime>>c.dueDate>>c.serviceTime;
        for(auto& k:s.externalStarts)readStart(k);
        RmpDuals d;d.stageId=s.stageId;int phase{},strategy{};
        f>>d.modelRevision>>phase>>strategy>>d.context.nodeId>>d.relaxCapacity>>d.stamp.modelGeneration>>d.stamp.ngRevision>>d.stamp.cutRevision;
        d.phase=static_cast<RmpPhase>(phase);d.context.strategy=static_cast<BranchStrategy>(strategy);
        PricingOptions o;int backend{},direction{},split{};
        f>>backend>>direction>>split>>o.meetingFraction>>o.bucketCount>>o.maxLabels
         >>o.maxNegativeRoutesPerStart>>o.timeLimitSeconds>>o.maxGraphNodes>>o.maxGraphArcs
         >>o.routeoptSupply>>o.frontierJoins>>o.bidirectionalBucketBounds>>o.shareBackwardLabels>>o.resourceCertifiedVisitDominance;
        o.backend=static_cast<PricingBackend>(backend);o.direction=static_cast<PricingDirection>(direction);
        o.splitResource=static_cast<BidirectionalSplitResource>(split);o.balanceBidirectional=false;
        for(const auto& c:s.customers)f>>d.customers[c.id];
        for(const auto& k:s.externalStarts){double cap{};f>>d.externalStarts[k.startKey]>>cap;if(d.relaxCapacity)d.capacityDuals[k.startKey]=cap;}
        auto data=std::make_shared<const StageData>(s);bool hasNg{};f>>hasNg;
        if(hasNg) {
            auto ng=std::make_shared<NgState>();ng->data=data;std::size_t size{};f>>ng->revision>>size;
            if(size!=n+1)throw std::invalid_argument("ng size mismatch");
            ng->neighborhoods.resize(size);for(auto& bits:ng->neighborhoods){std::string text;f>>text;bits=RouteOpt::routeOptLong(text);}
            d.ng=std::move(ng);
        }
        if(!f)throw std::invalid_argument("truncated replay input");
        std::string trailing;if(f>>trailing)throw std::invalid_argument("extra replay input");
        if(argc==3) {
            if(std::string(argv[2])!="control")throw std::invalid_argument("unknown replay variant");
            o.routeoptSupply=false;o.frontierJoins=false;
        }
        DVRP_PricingController p(data,d.context);p.bindNg(d.ng);auto r=p.price(d,o);
        std::cout<<std::setprecision(17)<<"REPLAY status="<<int(r.status)<<" seconds="<<r.seconds
            <<" candidates="<<r.candidates.size()<<" joins="<<r.statistics.joinChecks
            <<" frontier="<<r.statistics.frontierConnections<<" threshold_queries="<<r.statistics.candidateThresholdQueries<<'\n';
        for(const auto& k:r.starts){std::cout<<"MIN start="<<k.startKey<<" feasible="<<k.hasFeasibleRoute;
            if(k.minimumReducedCost)std::cout<<" rc="<<*k.minimumReducedCost;std::cout<<'\n';}
        if(r.status!=PricingStatus::Complete){std::cerr<<r.message<<'\n';return 1;}return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
