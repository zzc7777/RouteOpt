// Independent flow/violation oracle and exhaustive cancellation/allocation probes.
#include "cut_test_support.hpp"
#include "rcc_controller.hpp"
#include "dvrp_guard.hpp"
#include "capsep.h"
#include <iostream>
using namespace CutTest;
using namespace RouteOpt;
using namespace RouteOpt::Cuts;
namespace {
const std::vector<std::vector<int>> triangle{{1,2},{1,3},{2,3}};
std::vector<CutColumnView> views(const std::vector<std::vector<int>>& seq,const std::vector<double>& weights) {
    std::vector<CutColumnView> out;for(std::size_t j=0;j<seq.size();++j)out.push_back({seq[j],weights[j]});return out;
}
RccSeparationResult run(SeparationBudget b={},RccSeparationOptions o={},std::vector<CutDefinition> old={}) {
    auto v=views(triangle,{.5,.5,.5});SeparationWork w{b};return RCCs::separateRcc(std::vector<double>{1,1,1},2,v,old,o,w);
}
void projection() {
    std::vector<std::vector<int>> seq{{},{1},{1,2,1},{3,2}};auto v=views(seq,{1,.25,.2,.3});SeparationWork w;
    auto p=RCCs::projectFlows(3,v,w);std::map<std::pair<int,int>,double> got;
    for(std::size_t j=1;j<p.value.size();++j)got[{p.tail[j],p.head[j]}]=p.value[j];
    close(got[{1,4}],.9);close(got[{1,2}],.4);close(got[{2,3}],.3);close(got[{2,4}],.3);close(got[{3,4}],.3);
    check(got.size()==5,"empty route generated edge/depot loop");
    auto reverse=seq;for(auto& r:reverse)std::reverse(r.begin(),r.end());SeparationWork w2;auto q=RCCs::projectFlows(3,views(reverse,{1,.25,.2,.3}),w2);
    check(p.tail==q.tail && p.head==q.head && p.value==q.value,"undirected projection changed on reversal");
    std::vector<std::vector<int>> bad{{0}};bool rejected=false;try{RCCs::projectFlows(3,views(bad,{1}),w);}catch(...){rejected=true;}check(rejected,"source mistaken for customer");
}
void candidates() {
    auto r=run();check(r.status==SeparationStatus::Complete,r.message);check(!r.candidates.empty(),"missed triangle capacity cut");
    auto c=r.candidates.front();check(c.customers==std::vector<int>({1,2,3}) && c.rhs==1,"candidate not independently normalized");close(c.violation,.5);
    check(r.statistics.libraryPolls>0 && r.statistics.libraryAllocations>0 && r.statistics.libraryLiveBlocks==0,"library not invoked/cleaned");
    auto repeated=run({}, {},{{1,CutFamily::Rcc,c.customers,c.rhs}});check(repeated.status==SeparationStatus::Complete && repeated.candidates.empty() && repeated.statistics.duplicates>0,"duplicate cut inserted");
    for(auto demand:std::vector<std::vector<double>>{{0,1,1},{1e15,1,1},{}}) {
        SeparationWork work;auto x=RCCs::separateRcc(demand,2,views(triangle,{.5,.5,.5}),{}, {},work);
        check(x.status==SeparationStatus::Skipped && x.statistics.libraryAllocations==0,"unsupported input entered CVRPSEP");
    }
    // Tiny valid n, degree 2, integer routes: library's feasibility flag never becomes a solver result.
    for(int n=1;n<=2;++n){std::vector<double> d(n,1);std::vector<std::vector<int>> s;for(int i=1;i<=n;++i)s.push_back({i});SeparationWork w;
        auto x=RCCs::separateRcc(d,2,views(s,std::vector<double>(n,1)),{}, {},w);check(x.status==SeparationStatus::Complete && x.candidates.empty(),x.message);}
    RccSeparationOptions o;o.maxNewCuts=0;check(run({},o).status==SeparationStatus::SoftLimit,"batch soft cap");
    std::vector<std::vector<int>> walk{{1,2,1},{3,4,3},{2,4}};SeparationWork work;
    auto ng=RCCs::separateRcc(std::vector<double>{1,1,1,1},3,views(walk,{.5,.5,.5}),{}, {},work);
    check(ng.status==SeparationStatus::Complete && !ng.candidates.empty(),"repeated ng connections lost capacity violation");
    for(const auto& cut:ng.candidates){std::set<int> m(cut.customers.begin(),cut.customers.end());double lhs=0;for(const auto& r:walk)for(std::size_t j=1;j<r.size();++j)lhs+=.5*int(m.contains(r[j-1])&&m.contains(r[j]));close(lhs-cut.rhs,cut.violation);}
}
void limits() {
    const auto normal=run();check(normal.status==SeparationStatus::Complete,normal.message);
    std::size_t inside=0;
    for(std::size_t n=0;n<normal.statistics.work;++n){SeparationBudget b;b.maxWork=n;auto r=run(b);
        check(r.status==SeparationStatus::SoftLimit && r.candidates.empty() && r.statistics.libraryLiveBlocks==0,"partial/cancelled candidates escaped");if(r.statistics.libraryAllocations)++inside;}
    check(inside>0,"no in-library cancellation exercised");
    SeparationBudget b;b.deadline=std::chrono::steady_clock::now();check(run(b).status==SeparationStatus::TimeLimit,"hard deadline misclassified");
    b={};b.maxLibraryBytes=1;auto limited=run(b);check(limited.status==SeparationStatus::ResourceLimit && limited.candidates.empty() && limited.statistics.libraryLiveBlocks==0,"allocation budget cleanup");
    check(run().status==SeparationStatus::Complete,"retry used cancelled state");
    std::cout<<"cancellation_prefixes="<<normal.statistics.work<<" inside_library="<<inside<<'\n';
}
void raw(std::size_t failure,DvrpCvrpsep::Statistics& memory,std::function<void()> poll) {
    DvrpCvrpsep::Guard guard(poll,memory,64*1024*1024,failure);
    CnstrMgrPointer old=nullptr,found=nullptr;CMGR_CreateCMgr(&old,32);CMGR_CreateCMgr(&found,32);
    // Nontrivial fractional graph exercises shrinking, max-flow and greedy, not just component cuts.
    double d[]{0,1,1,1,1,1,1};std::vector<int>a{0},b{0};std::vector<double>x{0};
    for(int i=1;i<=6;++i){a.push_back(i);b.push_back(7);x.push_back(1);for(int j=i+1;j<=6;++j){a.push_back(i);b.push_back(j);x.push_back(.2);}}
    char ignored=0;double vio=0;CAPSEP_SeparateCapCuts(6,d,3,int(x.size()-1),a.data(),b.data(),x.data(),old,32,1e-6,1e-6,&ignored,&vio,found);
    CMGR_FreeMemCMgr(&found);CMGR_FreeMemCMgr(&old);
}
void allocations() {
    DvrpCvrpsep::Statistics full;raw(SIZE_MAX,full,[]{});check(full.allocations>20 && full.liveBlocks==0,"allocation probe too small");
    for(std::size_t i=0;i<full.allocations;++i){DvrpCvrpsep::Statistics m;bool hit=false;try{raw(i,m,[]{});}catch(const std::bad_alloc&){hit=true;}check(hit && m.liveBlocks==0 && m.liveBytes==0,"allocation prefix leaked");}
    // Actual callback exception *inside* the legacy library, at every poll boundary.
    for(std::size_t i=1;i<=full.polls;++i){DvrpCvrpsep::Statistics m;std::size_t count=0;bool hit=false;
        try{raw(SIZE_MAX,m,[&]{if(++count==i)throw SeparationStop{SeparationStatus::TimeLimit};});}catch(const SeparationStop&){hit=true;}
        check(hit && m.liveBlocks==0,"in-library hard cancellation leaked");}
    DvrpCvrpsep::Statistics retry;raw(SIZE_MAX,retry,[]{});check(retry.allocations==full.allocations && retry.polls==full.polls,"retry depends on cancelled scratch state");
    std::cout<<"allocation_prefixes="<<full.allocations<<" library_poll_prefixes="<<full.polls<<'\n';
}
void random() {
    std::mt19937 rng(20261118);std::size_t accepted=0;
    for(int t=0;t<100;++t) {
        // Convex mixtures of full customer permutations have coverage 1; capacity cuts may separate them.
        int n=3+rng()%3;std::vector<std::vector<int>> seq(4);for(auto& s:seq){for(int i=1;i<=n;++i)s.push_back(i);std::shuffle(s.begin(),s.end(),rng);}
        std::vector<double> d(n);for(auto& v:d)v=1+rng()%3;const double capacity=3+rng()%5;
        SeparationWork work;auto r=RCCs::separateRcc(d,capacity,views(seq,{.25,.25,.25,.25}),{}, {},work);
        check(r.status==SeparationStatus::Complete,r.message);
        for(const auto& c:r.candidates){++accepted;std::set<int> members(c.customers.begin(),c.customers.end());int sum=0;for(int i:members)sum+=int(d[i-1]);int k=0;while(k*int(capacity)<sum)++k;check(c.rhs==int(members.size())-k,"oracle RHS");
            double lhs=0;for(const auto& s:seq)for(std::size_t j=1;j<s.size();++j)lhs+=.25*int(members.contains(s[j-1])&&members.contains(s[j]));close(lhs-c.rhs,c.violation);check(c.violation>1e-6,"unviolated candidate accepted");}
    }
    check(accepted>0,"no random separation exercised");std::cout<<"random_stages=100 accepted="<<accepted<<'\n';
    // No enumeration: a 100-customer convex combination of feasible full routes.
    std::vector<std::vector<int>> large(2);for(int i=1;i<=100;++i)large[0].push_back(i);
    large[1]=large[0];std::reverse(large[1].begin(),large[1].end());SeparationWork scale;
    auto hundred=RCCs::separateRcc(std::vector<double>(100,1),100,views(large,{.5,.5}),{}, {},scale);
    check(hundred.status==SeparationStatus::Complete && hundred.candidates.empty(),"100-customer feasible LP separated/unfinished");
    check(hundred.statistics.libraryLiveBlocks==0,"large graph not cleaned");std::cout<<"customers=100 work="<<hundred.statistics.work<<" peak_library_bytes="<<hundred.statistics.libraryPeakBytes<<'\n';
}
}
int main(int argc,char** argv){try{std::string c=argc>1?argv[1]:"";if(c=="projection")projection();else if(c=="candidates")candidates();else if(c=="limits")limits();else if(c=="allocations")allocations();else if(c=="random")random();else throw std::runtime_error("unknown case");std::cout<<"PASS "<<c<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
