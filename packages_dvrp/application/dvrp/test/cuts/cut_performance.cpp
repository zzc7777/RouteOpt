// Observational C1 root-LP experiment. No enumeration, BP tree, or production policy change.
#include "root_cg_controller.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt;
namespace {
using Clock=std::chrono::steady_clock;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
const char* name(RootCgStatus s){switch(s){
    case RootCgStatus::LpConverged:return "LpConverged";
    case RootCgStatus::LpInfeasible:return "LpInfeasible";
    case RootCgStatus::TimeLimit:return "TimeLimit";
    case RootCgStatus::ResourceLimit:return "ResourceLimit";
    case RootCgStatus::IterationLimit:return "IterationLimit";
    case RootCgStatus::NumericalUnresolved:return "NumericalUnresolved";
    default:return "Error";}}
const char* name(Cuts::SeparationStatus s){switch(s){
    case Cuts::SeparationStatus::Complete:return "Complete";
    case Cuts::SeparationStatus::Skipped:return "Skipped";
    case Cuts::SeparationStatus::SoftLimit:return "SoftLimit";
    case Cuts::SeparationStatus::Partial:return "Partial";
    case Cuts::SeparationStatus::TimeLimit:return "TimeLimit";
    case Cuts::SeparationStatus::ResourceLimit:return "ResourceLimit";
    default:return "Error";}}
void number(std::optional<double> x){if(x)std::cout<<*x;else std::cout<<"null";}
void sequence(const std::vector<int>& ids){std::cout<<'[';for(std::size_t i=0;i<ids.size();++i)std::cout<<(i?",":"")<<ids[i];std::cout<<']';}
StageProblem read(const char* path){
    // Same generated eight-column/START fixture convention as the existing performance harness.
    // Not the production reader; START is a frozen-stage test record, never a new instance format.
    StageProblem s;s.stageId=1;std::ifstream file(path);require(bool(file),"cannot read fixture");std::string line;
    while(std::getline(file,line)){
        if(line.starts_with("START ")){std::istringstream row(line.substr(6));StartSpec k;k.kind=StartKind::External;
            require(bool(row>>k.startKey>>k.locationCustomerId>>k.location.x>>k.location.y>>k.startTime>>k.remainingCapacity),"invalid START");s.externalStarts.push_back(k);continue;}
        std::istringstream row(line);std::vector<double> v;double x;while(row>>x)v.push_back(x);
        if(v.size()==2)s.originStart.remainingCapacity=v[1];
        if(v.size()!=8)continue;
        require(v[7]==0,"performance stage must be fully disclosed");
        if(v[0]==0){s.originStart.location={v[1],v[2]};s.returnDepot={{v[1],v[2]},v[5]};}
        else s.customers.push_back({int(v[0]),{v[1],v[2]},v[3],v[4],v[5],v[6]});
    }
    return s;
}
void snapshot(std::size_t round,const RootCgResult& r,const StageProblem& s){
    std::cout<<"ROUND index="<<round<<" status="<<name(r.status)<<" seconds="<<r.seconds<<" lp=";
    if(r.snapshot && r.snapshot->lp.phase==RmpPhase::Cost)number(r.snapshot->lp.objective);else number({});
    std::cout<<" cuts="<<(r.cuts?r.cuts->definitions.size():0)<<" message="<<std::quoted(r.message)<<'\n';
    if(r.cuts)for(const auto& c:r.cuts->definitions){std::cout<<"CUT round="<<round<<" id="<<c.id<<" rhs="<<c.rhs<<" customers=";
        std::vector<int> ids;for(int i:c.customers)ids.push_back(s.customers.at(i-1).id);sequence(ids);std::cout<<'\n';}
    if(r.status!=RootCgStatus::LpConverged || !r.snapshot)return;
    const auto& p=*r.snapshot;
    for(std::size_t j=0;j<p.columns.size();++j)if(p.lp.lambda[j]!=0){
        const auto& c=p.columns[j];std::cout<<"COLUMN round="<<round<<" weight="<<p.lp.lambda[j]<<" cost="<<c.cost<<" start="<<c.route.startKey<<" customers=";
        sequence(c.route.customerSequence);std::cout<<'\n';}
}
}
int main(int argc,char** argv){try{
    require(argc==5 || argc==6,"cut_performance fixture seconds plain|bucket off|rcc [fixed|dynamic-first]");
    const auto stage=read(argv[1]);const double seconds=std::stod(argv[2]);require(seconds>0 && seconds<=300,"budget in (0,300]");
    const std::string backend=argv[3],mode=argv[4],memory=argc==6?argv[5]:"fixed";
    require(backend=="plain"||backend=="bucket","backend");require(mode=="off"||mode=="rcc","mode");
    require(memory=="fixed"||memory=="dynamic-first","ng mode");
    const auto begin=Clock::now(),deadline=begin+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
    StageSolveSession session(stage);NodeState node; // No branches: isolates separation/CG, no mandatory BP ng refinement.
    RootCgOptions options(backend=="plain"?PricingBackend::PlainLabeling:PricingBackend::BucketGraph);
    options.useHeuristicPricing=true;options.pricing.maxNegativeRoutesPerStart=16;
    options.ng.enabled=true;options.ng.initialSize=8;options.ng.maxAugmentationRounds=0;
    const int maxRounds=mode=="off"?0:3;
    std::vector<RootCgResult> rounds;std::vector<std::string> separationLog;
    std::string status="Error",stop="",message="";
    double separateSeconds=0,commitSeconds=0;std::size_t cutCount=0,separationWork=0;
    std::optional<double> lowerBound,firstLp,lastClosedLp;
    auto remaining=[&]{return std::max(0.,std::chrono::duration<double>(deadline-Clock::now()).count());};
    for(int round=0;round<=maxRounds;++round){
        if(remaining()==0){status="TimeLimit";stop="total_deadline";break;}
        // Diagnostic only: optionally finish the existing dynamic-ng root first,
        // then hold that inherited memory fixed to measure the extra RCC effect.
        options.ng.maxAugmentationRounds=memory=="dynamic-first" && round==0?3:0;
        options.timeLimitSeconds=options.rmp.timeLimitSeconds=options.pricing.timeLimitSeconds=remaining();
        rounds.push_back(DVRP_NodeSolver{}.solve(session,node,options));const auto& r=rounds.back();status=name(r.status);message=r.message;
        if(r.retainedLowerBound)lowerBound=std::max(lowerBound.value_or(0),*r.retainedLowerBound);
        if(r.status!=RootCgStatus::LpConverged){stop="node_incomplete";break;}
        require(r.snapshot && r.snapshot->bound,"missing closed LP");
        lastClosedLp=r.snapshot->lp.objective;if(round==0)firstLp=lastClosedLp;
        lowerBound=std::max(lowerBound.value_or(0),r.snapshot->bound->lowerBound);
        if(round==maxRounds){stop=round?"round_cap":"cuts_off";break;}
        Cuts::SeparationBudget budget;budget.deadline=deadline;
        const auto sepBegin=Clock::now();auto batch=separateRccCuts(session.data(),r.snapshot->lp,r.snapshot->columns,{},budget);
        separateSeconds+=std::chrono::duration<double>(Clock::now()-sepBegin).count();separationWork+=batch.statistics.work;
        std::ostringstream line;line<<std::setprecision(17)<<"SEPARATION round="<<round<<" status="<<name(batch.status)<<" candidates="<<batch.candidates.size()
            <<" seconds="<<batch.statistics.seconds<<" work="<<batch.statistics.work<<" message="<<std::quoted(batch.message)<<'\n';
        for(const auto& c:batch.candidates){line<<"NEWCUT round="<<round<<" rhs="<<c.rhs<<" violation="<<c.violation<<" customers=[";
            for(std::size_t i=0;i<c.customers.size();++i)line<<(i?",":"")<<stage.customers.at(c.customers[i]-1).id;line<<"]\n";}
        separationLog.push_back(line.str());
        if(batch.status==Cuts::SeparationStatus::SoftLimit || batch.status==Cuts::SeparationStatus::Skipped){stop=name(batch.status);break;}
        if(batch.status!=Cuts::SeparationStatus::Complete){status=name(batch.status);stop="separator_incomplete";message=batch.message;break;}
        if(batch.candidates.empty()){stop="no_candidates";break;}
        const auto commitBegin=Clock::now();
        try{node.cuts=session.withSeparatedRccCuts(batch,r.snapshot->lp,r.snapshot->columns,budget);}
        catch(const Cuts::SeparationStop& e){status=name(e.status);stop="commit_incomplete";break;}
        commitSeconds+=std::chrono::duration<double>(Clock::now()-commitBegin).count();cutCount=node.cuts->definitions.size();
        node.ng=r.ng;node.seedRoutes=r.inheritableRoutes;
    }
    const double elapsed=std::chrono::duration<double>(Clock::now()-begin).count();
    if(elapsed>=seconds && status=="LpConverged"){status="TimeLimit";stop="total_deadline";}
    // Serialize witnesses outside the measured algorithm interval; timers include session creation and all cut work.
    std::cout<<std::setprecision(17);for(std::size_t i=0;i<rounds.size();++i)snapshot(i,rounds[i],stage);
    for(const auto& line:separationLog)std::cout<<line;
    std::size_t iterations=0,calls=0,labels=0,dominance=0,added=0,inherited=0,ngChanges=0,graphBuilds=0;
    double lpSeconds=0,pricingSeconds=0,graphSeconds=0,exactSeconds=0,optimizeSeconds=0;
    for(const auto& r:rounds){inherited+=r.inheritedColumns;ngChanges+=r.ngAugmentations+r.ngMandatoryAugmentations;
        for(const auto& it:r.iterations){++iterations;lpSeconds+=it.lpSeconds;pricingSeconds+=it.pricingSeconds;added+=it.addedColumns;optimizeSeconds+=it.rmpData.optimizeSeconds;
            if(it.pricingStatistics){++calls;const auto& p=*it.pricingStatistics;labels+=p.generatedLabels;dominance+=p.dominanceChecks;graphSeconds+=p.graphBuildSeconds;graphBuilds+=p.graphBuilds;}
            if(it.pricingLevel==PricingLevel::Exact)exactSeconds+=it.pricingSeconds;}}
    require(memory!="fixed" || ngChanges==0,"fixed-memory experiment unexpectedly changed ng");
    std::cout<<"RESULT status="<<status<<" stop="<<stop<<" seconds="<<elapsed<<" initial_seconds="<<(rounds.empty()?0:rounds[0].seconds)
        <<" lp_initial=";number(firstLp);std::cout<<" lp_final=";number(lastClosedLp);std::cout<<" lb=";number(lowerBound);
    std::cout<<" cuts="<<cutCount<<" cg_calls="<<rounds.size()<<" separation_seconds="<<separateSeconds<<" commit_seconds="<<commitSeconds
        <<" work="<<separationWork<<" iterations="<<iterations<<" pricing_calls="<<calls<<" labels="<<labels<<" dominance="<<dominance
        <<" lp_seconds="<<lpSeconds<<" optimize_seconds="<<optimizeSeconds<<" pricing_seconds="<<pricingSeconds<<" exact_seconds="<<exactSeconds
        <<" graph_seconds="<<graphSeconds<<" graph_builds="<<graphBuilds<<" added="<<added<<" inherited="<<inherited<<" ng_changes="<<ngChanges<<" message="<<std::quoted(message)<<'\n';
    return status=="LpConverged"?0:4;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
