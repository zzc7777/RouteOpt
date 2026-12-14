/* Diagnostic replay of complete root pricing inputs. RouteOpt GPL-3.0.
 * Not an optimality oracle: use the independent tests for correctness. */
#include "pricing_internal.hpp"
#include "cut_controller.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
namespace {
void require(bool valid,const char* reason) {
    if(!valid)throw std::invalid_argument(reason);
}
void expect(std::istream& f,const char* token) {
    std::string actual;f>>actual;
    if(actual!=token)throw std::invalid_argument(std::string("expected replay section: ")+token);
}
std::size_t count(std::istream& f,std::size_t limit) {
    std::size_t size{};require(bool(f>>size)&&size<=limit,"invalid replay count");return size;
}
void readSequence(std::istream& f,std::vector<int>& v,std::size_t n) {
    v.resize(count(f,n));for(int& id:v)f>>id;
}
PricedRoute readRoute(std::istream& f,std::size_t n) {
    PricedRoute p;f>>p.route.startKey>>p.cost>>p.reducedCost;
    readSequence(f,p.route.customerSequence,n);return p;
}
void readCuts(std::istream& f,const std::shared_ptr<const StageData>& data,RmpDuals& d) {
    const std::size_t n=data->n();
    expect(f,"CUTS");auto state=std::make_shared<CutState>();state->data=data;f>>state->revision;
    state->definitions.resize(count(f,10000));
    require(!state->definitions.empty(),"v2 requires cuts");
    for(auto& c:state->definitions){
        int family{},mode{};double dual{};
        f>>c.id>>family>>c.rhs>>c.numerator>>c.denominator>>mode>>c.requiredForFeasibility>>dual;
        c.family=static_cast<RouteOpt::Cuts::CutFamily>(family);
        c.memoryMode=static_cast<RouteOpt::Cuts::LmMemoryMode>(mode);
        readSequence(f,c.customers,n);readSequence(f,c.multipliers,n);readSequence(f,c.memory,n);
        c.arcMemory.resize(count(f,n*n));for(auto& [a,b]:c.arcMemory)f>>a>>b;
        require(d.cutDuals.emplace(c.id,dual).second,"duplicate cut price");
    }
    d.cuts=state;validateCutState(*state,*data);validateCutDuals(state,d);
}
template<class T>
void verifySequence(std::istream& f,const std::vector<T>& values) {
    require(count(f,values.size())==values.size(),"bucket topology size mismatch");
    for(const auto& expected:values){
        T x{};require(bool(f>>x)&&x==expected,"bucket topology or traversal order mismatch");
    }
}
void verifyGraph(std::istream& f,const PricingDetail::BucketGraph& g) {
    expect(f,"GRAPH");std::size_t dependencies{};f>>dependencies;
    require(dependencies==g.dependencyEntries,"bucket dependencies mismatch");
    verifySequence(f,g.lower);
    for(const auto& b:g.buckets)verifySequence(f,b.bucketArcs);
    for(const auto& bin:g.order){
        require(count(f,bin.size())==bin.size(),"bucket SCC count mismatch");
        for(const auto& component:bin)verifySequence(f,component);
    }
}
void verifyGraphs(std::istream& f,const std::shared_ptr<const StageData>& data,const RmpDuals& d,PricingOptions o,
                  PricingDetail::BucketAxis axis,int version) {
    using namespace PricingDetail;
    // V2 stores the historical completion-time graph. Verify that archive
    // separately; actual pricing may rebuild a service-start topology.
    o.timeLimitSeconds=60;
    PreparedStage stage(data,d.context);stage.cuts=d.cuts;stage.ng=d.ng;
    Budget budget{Clock::now(),o};PricingStatistics stats;
    Work rules(stage,data->stage.originStart,d,budget,stats,nullptr,nullptr,false);
    // V3 used sorted SCCs even on the capacity and service-start axes.
    // Match the archived order exactly, then price with the current controller.
    const auto order=version==3?BucketOrder::CapturedV3:
        o.orderByBucketArcs?BucketOrder::RetainedArcs:BucketOrder::Current;
    const auto forward=buildBucketGraph(rules,false,0,0,axis,order);
    verifyGraph(f,forward);
    verifyGraph(f,buildBucketGraph(rules,true,forward.buckets.size(),forward.adjacencyEntries,axis,order));
}
bool near(double a,double b,double eps=1e-9) {
    return std::isfinite(a)&&std::isfinite(b)&&std::abs(a-b)<=eps*std::max({1.,std::abs(a),std::abs(b)});
}
// The LP is evidence, not a new master problem. Compare every real column
// against the actual sparse solver matrix, including zero-lambda columns.
void verifyModel(std::istream& f,const RmpDuals& d) {
    const auto& data=*d.cuts->data;
    const auto& s=data.stage;
    expect(f,"LP");double objective{},soft{};bool repricing{};f>>objective>>repricing>>soft;
    const auto nr=s.customers.size()+d.cutDuals.size();
    require(count(f,nr)==nr,"LP row count mismatch");
    const auto nc=count(f,1000000);
    std::vector<double> raw(nr),projected(nr),activity(nr),rhs(nr);
    std::map<int,std::size_t> customerRows;
    std::map<RouteOpt::Cuts::CutId,std::size_t> cutRows;
    for(std::size_t h=0;h<nr;++h){
        std::size_t index{},id{};int key{};char sense{};
        f>>index>>key>>id>>rhs[h]>>sense>>raw[h];
        require(index==h && std::isfinite(raw[h]),"bad LP row index or dual");
        if(id){
            auto& cuts=d.cuts->definitions;
            auto it=std::find_if(cuts.begin(),cuts.end(),[&](const auto& c){return c.id==id;});
            require(it!=cuts.end() && cutRows.emplace(id,h).second && sense=='L' && rhs[h]==it->rhs,
                    "LP cut row mismatch");
            projected[h]=d.cutDuals.at(id);
            require(raw[h]<=RouteOpt::TOLERANCE && projected[h]==std::min(0.,raw[h]),"LP cut price mismatch");
        }else{
            require(customerRows.emplace(key,h).second && sense=='E' && rhs[h]==1,"LP customer row mismatch");
            projected[h]=d.customers.at(key);
            require(raw[h]==projected[h],"LP customer price mismatch");
        }
    }
    double total=0;int previous=-1;
    std::vector<double> coefficients(nr);
    for(std::size_t j=0;j<nc;++j){
        std::size_t id{};int lp{};double lambda{},rawRc{};
        f>>id>>lp>>lambda>>rawRc;
        auto p=readRoute(f,s.customers.size());
        require(id==j && lp>previous && lambda>=-RouteOpt::TOLERANCE && p.route.startKey==s.originStart.startKey &&
                !p.route.customerSequence.empty() && ngRouteAllowed(p.route,*d.ng,d.context),"invalid real LP column");
        previous=lp;
        std::fill(coefficients.begin(),coefficients.end(),0.);
        double cost=0;auto last=s.originStart.location;
        for(int key:p.route.customerSequence){
            const auto& c=s.customers.at(data.index.at(key)-1);
            ++coefficients.at(customerRows.at(key));cost+=routeOptDistance(last,c.location);last=c.location;
        }
        cost+=routeOptDistance(last,s.returnDepot.location);
        require(near(p.cost,cost),"LP route cost mismatch");total+=lambda*cost;
        for(auto [cut,value]:evaluateCuts(*d.cuts,p.route))coefficients.at(cutRows.at(cut))=value;
        double rc=cost,unprojected=cost;
        const auto entries=count(f,nr);std::size_t seen=0;
        for(std::size_t h=0;h<nr;++h)if(coefficients[h]){
            std::size_t row{};double value{};f>>row>>value;
            require(++seen<=entries && row==h && value==coefficients[h],"LP column coefficient mismatch");
            activity[h]+=lambda*value;
            rc-=projected[h]*value;unprojected-=raw[h]*value;
        }
        require(entries==seen && near(rawRc,unprojected,RouteOpt::TOLERANCE) && near(p.reducedCost,rc),
                "LP reduced cost mismatch");
    }
    require(near(objective,total,RouteOpt::TOLERANCE),"LP objective mismatch");
    for(auto [id,h]:customerRows)require(std::abs(activity[h]-1)<=RouteOpt::TOLERANCE,"LP coverage mismatch");
    for(auto [id,h]:cutRows)require(activity[h]<=rhs[h]+RouteOpt::TOLERANCE,"LP cut activity mismatch");
    expect(f,"END");
    std::cout<<"LP columns="<<nc<<" rows="<<nr<<" objective="<<objective<<" repricing="<<repricing
             <<" cut_soft_limit="<<soft<<" coefficients=verified\n";
}
PricingResult readCapture(std::istream& f,const std::shared_ptr<const StageData>& data,RmpDuals& d,PricingOptions& o,
                          int version,std::map<int,std::size_t>& slots) {
    const auto n=data->stage.customers.size();
    std::size_t call{};bool balanced{},hasUpper{};double configured{},upper{},tol{},rcTol{};
    expect(f,"CALL");
    f>>call>>configured>>balanced>>o.bidirectionalHeuristics>>o.cacheBucketGraph>>o.safeArcs.enabled
     >>o.safeArcs.jumpArcs>>o.safeArcs.maxWork>>hasUpper>>upper>>tol>>rcTol;
    const bool time=o.splitResource==BidirectionalSplitResource::Time && d.relaxCapacity;
    const bool capacity=version>=3 && o.splitResource==BidirectionalSplitResource::Capacity && !d.relaxCapacity;
    require(call && data->stage.externalStarts.empty() && (time || capacity) && d.ng && d.phase==RmpPhase::Cost &&
            o.backend==PricingBackend::BucketGraph && o.direction==PricingDirection::Bidirectional &&
            !o.safeArcs.enabled && o.cacheBucketGraph &&
            o.bucketCount && o.maxGraphNodes<=100000 && o.maxGraphArcs<=5000000 &&
            o.meetingFraction>=0 && o.meetingFraction<=1 && (balanced || configured==o.meetingFraction),
            "unsupported cut replay domain");
    using Axis=PricingDetail::BucketAxis;
    auto axis=Axis::Completion;
    if(version>=3) {
        int raw{};bool limited{};double seconds{};
        expect(f,"TRIAL");f>>raw>>limited>>seconds;
        if(o.routeoptSupply)axis=capacity?Axis::Capacity:Axis::ServiceStart;
        require(f && raw==int(axis) && std::isfinite(seconds) && seconds>=0 &&
                (limited || seconds==0.),"invalid replay trial");
        if(limited)o.cutDirectionSeconds=seconds;
    }
    if(version>=5) {
        int raw{};expect(f,"ORDER");f>>raw;
        using Order=PricingDetail::BucketOrder;
        require(f && (raw==int(Order::Current) ||
                      (raw==int(Order::RetainedArcs) && axis!=Axis::Completion)),
                "invalid replay bucket order");
        o.orderByBucketArcs=raw==int(Order::RetainedArcs);
    }
    if(version>=4) {
        expect(f,"SLOTS");
        const auto entries=count(f,data->sourceDistances.size());
        for(std::size_t i=0;i<entries;++i) {
            int key{};std::size_t size{};
            require(bool(f>>key>>size)&&slots.emplace(key,size).second,"invalid replay frontier slots");
        }
    }
    require(tol==RouteOpt::TOLERANCE && rcTol==RouteOpt::RC_TOLERANCE,"pricing tolerances changed");
    if(hasUpper)o.incumbentRouteCost=upper;
    readCuts(f,data,d);validateNgState(*d.ng,*data);
    verifyGraphs(f,data,d,o,axis,version);
    std::cout<<"INPUT call="<<call<<" model="<<d.modelRevision<<" ng="<<d.stamp.ngRevision
             <<" cut_revision="<<d.stamp.cutRevision<<" cuts="<<d.cutDuals.size()
             <<" configured_fraction="<<configured<<" balance="<<balanced<<" effective_fraction="<<o.meetingFraction
             <<" captured_graph="<<(axis==Axis::Completion?"verified_completion":
                                    axis==Axis::Capacity?"verified_capacity":"verified_service_start")
             <<" time_limit="<<o.timeLimitSeconds<<" batch="<<o.maxNegativeRoutesPerStart<<'\n';
    expect(f,"RESULT");PricingResult r;auto& z=r.statistics;int status{};
    f>>status>>r.seconds>>z.meetingPoint>>z.forwardSeconds>>z.backwardSeconds>>z.joinSeconds
     >>z.forwardLabels>>z.backwardLabels>>z.dominanceChecks>>z.joinChecks;
    r.status=static_cast<PricingStatus>(status);
    r.starts.resize(count(f,1));r.candidates.resize(count(f,std::min(std::size_t(100000),o.maxNegativeRoutesPerStart)));
    require((r.status==PricingStatus::Complete && r.starts.size()==1) ||
            ((r.status==PricingStatus::TimeLimit || r.status==PricingStatus::ResourceLimit) &&
             r.starts.empty() && r.candidates.empty()),"invalid or failed reference result");
    for(auto& k:r.starts){
        f>>k.startKey>>k.hasFeasibleRoute;
        if(k.hasFeasibleRoute){
            double rc{};f>>rc;k.minimumReducedCost=rc;k.bestRoute=readRoute(f,n);
            require(k.startKey==k.bestRoute->route.startKey && rc==k.bestRoute->reducedCost,"invalid minimum witness");
        }
    }
    for(auto& p:r.candidates)p=readRoute(f,n);
    verifyModel(f,d);
    return r;
}
void summary(const char* name,const PricingResult& r) {
    const auto& z=r.statistics;
    std::cout<<name<<" status="<<int(r.status)<<" seconds="<<r.seconds
             <<" candidates="<<r.candidates.size()<<" joins="<<z.joinChecks<<" dominance="<<z.dominanceChecks
             <<" meeting="<<z.meetingPoint<<" forward="<<z.forwardLabels<<" backward="<<z.backwardLabels
             <<" forward_seconds="<<z.forwardSeconds<<" backward_seconds="<<z.backwardSeconds
             <<" join_seconds="<<z.joinSeconds;
    if(r.status!=PricingStatus::Complete)std::cout<<" interrupted=1";
}
void showRoute(const PricedRoute& p) {
    std::cout<<" cost="<<p.cost<<" customers=";
    bool first=true;
    for(int id:p.route.customerSequence){if(!first)std::cout<<',';std::cout<<id;first=false;}
    std::cout<<'\n';
}
bool sameRoute(const PricedRoute& a,const PricedRoute& b) {
    return a.route.startKey==b.route.startKey && a.route.customerSequence==b.route.customerSequence &&
           near(a.cost,b.cost) && near(a.reducedCost,b.reducedCost);
}
int compare(const PricingResult& before,const PricingResult& after,bool control) {
    if(before.status!=PricingStatus::Complete || after.status!=PricingStatus::Complete){
        std::cout<<"COMPARE complete=0 minimum=NA witness=NA batch=NA\n";return 1;
    }
    require(after.starts.size()==1,"missing replay start");
    const auto& a=before.starts.front();const auto& b=after.starts.front();
    const bool minimum=a.startKey==b.startKey && a.hasFeasibleRoute==b.hasFeasibleRoute &&
        a.minimumReducedCost.has_value()==b.minimumReducedCost.has_value() &&
        (!a.minimumReducedCost || near(*a.minimumReducedCost,*b.minimumReducedCost));
    const bool witness=a.bestRoute.has_value()==b.bestRoute.has_value() &&
        (!a.bestRoute || sameRoute(*a.bestRoute,*b.bestRoute));
    const auto mismatch=std::mismatch(before.candidates.begin(),before.candidates.end(),
                                      after.candidates.begin(),after.candidates.end(),sameRoute);
    const bool batch=mismatch.first==before.candidates.end() && mismatch.second==after.candidates.end();
    std::cout<<"COMPARE complete=1 minimum="<<minimum<<" witness="<<witness<<" batch="<<batch;
    if(!batch)std::cout<<" first_difference="<<(mismatch.first-before.candidates.begin());
    std::cout<<'\n';
    // The legacy supply ablation is allowed to choose a different ordered batch.
    return minimum && (control || (witness && batch))?0:3;
}
}
int main(int argc,char** argv) {
    try {
        if(argc<2||argc>3)throw std::invalid_argument("usage: dvrp_pricing_replay snapshot.txt [control]");
        std::ifstream f(argv[1]);std::string schema;int version{};f>>schema>>version;
        if(schema!="DVRP_REPLAY"||version<1||version>5)throw std::invalid_argument("unknown replay format");
        std::cout<<std::setprecision(17);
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
            ng->neighborhoods.resize(size);for(auto& bits:ng->neighborhoods){std::string text;f>>text;
                require(text.size()==bits.size(),"wrong ng bitset width");bits=RouteOpt::routeOptLong(text);}
            d.ng=std::move(ng);
        }
        std::optional<PricingResult> reference;
        std::map<int,std::size_t> slots;
        if(version>=2)reference=readCapture(f,data,d,o,version,slots);
        if(!f)throw std::invalid_argument("truncated replay input");
        std::string trailing;if(f>>trailing)throw std::invalid_argument("extra replay input");
        if(argc==3) {
            if(std::string(argv[2])!="control")throw std::invalid_argument("unknown replay variant");
            o.routeoptSupply=false;o.frontierJoins=false;
        }
        DVRP_PricingController p(data,d.context);p.bindNg(d.ng);p.bindCuts(d.cuts);
        if(reference){
            // The original call had two cache hits. Warm just the graphs:
            // zero label capacity stops before the first backward record.
            auto seed=o;seed.maxLabels=0;seed.timeLimitSeconds=60;seed.cutDirectionSeconds.reset();
            const auto warm=p.price(d,seed);
            require(warm.status==PricingStatus::ResourceLimit && warm.statistics.graphBuilds==2 &&
                    !warm.statistics.generatedLabels,"could not prime topology cache");
            summary("CAPTURED",*reference);std::cout<<'\n';
        }
        if(version>=4)PricingDetail::ReplayAccess::restoreSlots(p,std::move(slots));
        auto r=p.price(d,o);
        std::cout<<"ACTUAL graph="<<(o.routeoptSupply && !o.safeArcs.enabled && o.direction==PricingDirection::Bidirectional
            ? (o.splitResource==BidirectionalSplitResource::Capacity?"capacity":"service_start"):"completion")<<'\n';
        summary("REPLAY",r);
        std::cout<<" frontier="<<r.statistics.frontierConnections<<" threshold_queries="<<r.statistics.candidateThresholdQueries
                 <<" graph_hits="<<r.statistics.graphCacheHits<<" extensions="<<r.statistics.extendedLabels<<'\n';
        if(reference && r.status==PricingStatus::Complete)
            require(r.statistics.graphCacheHits==2 && near(reference->statistics.meetingPoint,r.statistics.meetingPoint),
                    "meeting point or graph cache mismatch");
        for(const auto& k:r.starts){std::cout<<"MIN start="<<k.startKey<<" feasible="<<k.hasFeasibleRoute;
            if(k.minimumReducedCost)std::cout<<" rc="<<*k.minimumReducedCost;
            if(k.bestRoute)showRoute(*k.bestRoute);else std::cout<<'\n';}
        if(reference)for(std::size_t j=0;j<r.candidates.size();++j){
            const auto& c=r.candidates[j];
            std::cout<<"CANDIDATE index="<<j<<" start="<<c.route.startKey<<" rc="<<c.reducedCost;showRoute(c);
        }
        if(r.status!=PricingStatus::Complete)std::cerr<<r.message<<'\n';
        if(r.status==PricingStatus::Error)return 2;
        if(reference)return compare(*reference,r,argc==3);
        return r.status==PricingStatus::Complete?0:1;
    }catch(const PricingDetail::Interrupted& e){std::cerr<<"graph preflight: "<<e.message<<'\n';return 2;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
