// Independent segmented-floor oracle; never calls the production state transition.
#include "lm_src_controller.hpp"
#include <algorithm>
#include <functional>
#include <cmath>
#include <iostream>
#include <map>
#include <random>
#include <cstdlib>
#include <new>
#include <set>
#include <stdexcept>
using namespace RouteOpt;
namespace AllocationFault {thread_local long remaining=-1;thread_local std::size_t calls=0;thread_local bool triggered=false;}
void* operator new(std::size_t n) {
    ++AllocationFault::calls;
    if(AllocationFault::remaining>=0 && AllocationFault::remaining--==0){AllocationFault::remaining=-1;AllocationFault::triggered=true;throw std::bad_alloc{};}
    if(auto p=std::malloc(n?n:1))return p;throw std::bad_alloc{};
}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete(void* p,std::size_t) noexcept {std::free(p);}
void* operator new[](std::size_t n){return ::operator new(n);}
void operator delete[](void* p) noexcept {::operator delete(p);}
void operator delete[](void* p,std::size_t) noexcept {::operator delete(p);}
void check(bool x,const char* why){if(!x)throw std::runtime_error(why);}
int oracle(const Cuts::CutDefinition& c,const std::vector<int>& seq) {
    std::map<int,int> weights;for(std::size_t i=0;i<c.customers.size();++i)weights[c.customers[i]]=c.multipliers.empty()?1:c.multipliers[i];
    const std::set<int> memory(c.memory.begin(),c.memory.end());
    int run=0,total=0;
    for(int i:seq){if(!memory.contains(i)){total+=run/c.denominator;run=0;}else run+=weights[i];}
    return total+run/c.denominator;
}
void values() {
    Cuts::CutDefinition c{1,Cuts::CutFamily::LmSrc,{1,2,3},1,{1,2,3}};
    check(Rank1Cuts::coefficient(c,std::vector<int>{1,4,2})==0,"reset");
    c.memory.push_back(4);check(Rank1Cuts::coefficient(c,std::vector<int>{1,4,2})==1,"retained memory");
    std::vector<int> seq;std::size_t count=0;
    std::function<void(int)> visit=[&](int depth){check(Rank1Cuts::coefficient(c,seq)==oracle(c,seq),"coefficient mismatch");++count;
        auto full=c;full.memory={1,2,3,4,5};check(oracle(c,seq)<=oracle(full,seq),"lm coefficient exceeds full SRC");
        if(!depth)return;for(int i=1;i<=5;++i){seq.push_back(i);visit(depth-1);seq.pop_back();}};
    visit(7);check(Rank1Cuts::coefficient(c,{})==0,"empty external");
    c.customers={1};c.rhs=0;seq.clear();visit(6);
    std::cout<<"segmented_checks="<<count<<'\n';
}
void memoryUnion() {
    using Mode=Cuts::LmMemoryMode;
    Cuts::CutDefinition c{1,Cuts::CutFamily::LmSrc,{1,2,3},1};
    c.byStart[0]={Mode::Node,{1,2,3,4},{}};
    c.byStart[19]={Mode::Node,{1,2,3,5},{}};
    std::vector<int> bridge{1,4,5,2},missing{1,6,2},direct{},one{1},two{2};
    std::vector<Cuts::CutColumnView> cols{{bridge,.5,19},{missing,.5,0},{direct,1.,19},{one,1.,0},{two,1.,19}};
    Cuts::SeparationWork w;
    auto before=c.byStart;
    check(Rank1Cuts::unionLhs(c,cols,w)==.5L && c.byStart==before,"node union or route reset");
    check(!Rank1Cuts::coefficient(c,bridge,0) && !Rank1Cuts::coefficient(c,bridge,19),"union leaked into regular memory");
    cols.push_back({bridge,-1e-10,0});
    check(std::abs(Rank1Cuts::unionLhs(c,cols,w)-(.5L-1e-10L))<1e-15L,"signed LP terms lost");
    c.byStart[0]={Mode::Arc,{},{{1,4},{4,5}}};
    c.byStart[19]={Mode::Arc,{},{{2,5},{3,6}}};
    cols.resize(2);
    check(Rank1Cuts::unionLhs(c,cols,w)==.5L,"undirected arc union or spurious endpoint clique");

    // Mixed: the node clique can bridge 1-4; explicit arcs bridge 4-5 and 5-2.
    c.customers={1,2,3,6};c.multipliers={2,1,1,1};c.denominator=3;
    c.byStart[0]={Mode::Node,{1,2,3,4,6},{}};
    c.byStart[19]={Mode::Arc,{},{{2,5},{4,5}}};
    Rank1Cuts::validate(c,6);
    std::vector<int> seq;
    std::function<void(int)> visit=[&](int depth){
        int total=0,run=0,previous=0;
        for(int i:seq) {
            const bool inside=previous!=5 && i!=5;
            const bool linked=(previous==5 && (i==2 || i==4)) || (i==5 && (previous==2 || previous==4));
            if(!inside && !linked){total+=run/3;run=0;}
            run+=i==1?2:(i==2 || i==3 || i==6);
            previous=i;
        }
        const Cuts::CutColumnView view{seq,1.,19};
        check(Rank1Cuts::unionLhs(c,{&view,1},w)==total+run/3,"mixed union weighted segment mismatch");
        if(depth)for(int i=1;i<=6;++i){seq.push_back(i);visit(depth-1);seq.pop_back();}
    };
    visit(5);
    w.budget.maxWork=w.used;before=c.byStart;
    try{(void)Rank1Cuts::unionLhs(c,cols,w);check(false,"union ignored budget");}
    catch(const Cuts::SeparationStop& e){check(e.status==Cuts::SeparationStatus::SoftLimit && c.byStart==before,"non-atomic union");}
}
void memory() {
    std::vector<std::vector<int>> routes{{1,4,5,3,6,2,7,1},{7,2,8,3},{5,3,4,1,7,9,2}};
    std::vector<Cuts::CutColumnView> views;for(const auto& r:routes)views.push_back({r,.2});
    Cuts::SeparationWork w;auto m=Rank1Cuts::buildMemory({1,2,3},{},views,0,w);
    check(m==std::vector<int>({1,2,3,4,5,7,8}),"paper Algorithm 2 memory");
    Cuts::CutDefinition c{1,Cuts::CutFamily::LmSrc,{1,2,3},1,m};
    check(oracle(c,routes[0])==2 && oracle(c,routes[1])==1 && oracle(c,routes[2])==1,"paper coefficients");
    m=Rank1Cuts::buildMemory({1,2,3},{6,9},views,0,w);check(m.size()==9,"memory not monotone");
}
void dominance() {
    // Exhaust all pairs of residues and common suffixes, including resets and repeated visits.
    Cuts::CutDefinition c{1,Cuts::CutFamily::LmSrc,{1,2,3},1,{1,2,3,4}};
    std::size_t checked=0;std::vector<int> suffix;
    std::function<void(int)> scan=[&](int depth){for(unsigned char a:{0,1})for(unsigned char b:{0,1}) {
        auto x=a,y=b;int ca=0,cb=0;for(int j:suffix){ca+=Rank1Cuts::advance(c,x,j);cb+=Rank1Cuts::advance(c,y,j);}
        auto sa=suffix,sb=suffix;if(a)sa.insert(sa.begin(),1);if(b)sb.insert(sb.begin(),1);
        check(ca==oracle(c,sa) && cb==oracle(c,sb),"suffix transition differs from independent floor");
        check(ca-cb<=(a>b?1:0),"dominance penalty insufficient");++checked;
    }if(depth)for(int j=1;j<=5;++j){suffix.push_back(j);scan(depth-1);suffix.pop_back();}};
    scan(7);std::cout<<"suffix_checks="<<checked<<'\n';
}
void validity() {
    std::size_t checks=0;
    for(unsigned mask=1;mask<32;++mask) {
        std::vector<int> base;for(int i=1;i<=5;++i)if(mask&(1u<<(i-1)))base.push_back(i);
        if(base.size()!=1 && base.size()!=3)continue;
        for(unsigned mem=mask;mem<32;++mem)if((mem&mask)==mask) {
            Cuts::CutDefinition c{1,Cuts::CutFamily::LmSrc,base,int(base.size()/2),{}};
            for(int i=1;i<=5;++i)if(mem&(1u<<(i-1)))c.memory.push_back(i);Rank1Cuts::validate(c,5);
            // All elementary route partitions of the five customers. Vehicle/start identity
            // can be arbitrary: the coefficient uses customer occurrences only.
            std::function<void(unsigned,int)> partition=[&](unsigned left,int lhs){if(!left){check(lhs<=c.rhs,"cut removes legal integer cover");++checks;return;}
                const unsigned anchor=left&(~left+1);
                for(unsigned subset=left;subset;subset=(subset-1)&left)if(subset&anchor) {
                    std::vector<int> route;for(int i=1;i<=5;++i)if(subset&(1u<<(i-1)))route.push_back(i);
                    do {partition(left^subset,lhs+oracle(c,route));}while(std::next_permutation(route.begin(),route.end()));
                }};partition(31,0);
        }
    }
    std::cout<<"integer_partition_checks="<<checks<<'\n';
    Cuts::CutDefinition c{1,Cuts::CutFamily::LmSrc,{1,2,3},1,{1,2,3}};
    for(int test=0;test<6;++test){auto bad=c;if(test==0)bad.customers={1,2};if(test==1)bad.memory={1,2};
        if(test==2)bad.denominator=3;if(test==3)bad.memory={1,2,3,6};if(test==4)bad.customers={1,1,3};if(test==5)bad.rhs=0;
        bool reject=false;try{Rank1Cuts::validate(bad,5);}catch(...){reject=true;}check(reject,"invalid lm cut accepted");}
}
void perStartWeighted() {
    using Mode=Cuts::LmMemoryMode;
    using Sequence=std::vector<int>;
    // Base {1,2,3,4}, weights (2,1,1,1)/3. Three groups contribute .5
    // each. No single start violates the cut. Other columns close coverage.
    const Sequence origin{1,5,2},vehicle{1,6,3},third{2,3,4},fill{4,5,6},single{7};
    std::vector<Cuts::CutColumnView> views{{origin,.5,0},{vehicle,.5,7},{third,.5,43},
        {fill,.5,0},{single,1.,0},{{},.5,7},{{},.5,43},{{},1.,105},{{},1.,109}};
    Cuts::LmSrcSeparationOptions o;
    o.perStart=true;o.startModes={{0,Mode::Node},{7,Mode::Arc},{43,Mode::Node},{105,Mode::Node},{109,Mode::Arc}};
    o.maxBaseSize=4;o.maxUpdates=o.maxCandidates=o.maxActiveCuts=256;
    Cuts::SeparationWork work;
    const auto first=Rank1Cuts::separate(7,views,{},o,work);
    check(first.status==Cuts::SeparationStatus::Complete,"per-start weighted separation");
    const auto it=std::find_if(first.candidates.begin(),first.candidates.end(),[](const auto& candidate) {
        const auto& c=candidate.definition;
        return c.customers==Sequence{1,2,3,4} && c.multipliers==Sequence{2,1,1,1} && c.denominator==3;
    });
    check(it!=first.candidates.end() && it->violation==.5,"global weighted candidate lost");
    auto cut=it->definition;cut.id=41;
    Rank1Cuts::validate(cut,7);
    check(cut.memory.empty() && cut.arcMemory.empty() && cut.byStart.size()==5 &&
          cut.byStart.at(0).memory==Sequence{1,2,3,4,5} &&
          cut.byStart.at(7).arcMemory==std::vector<std::pair<int,int>>{{1,6},{3,6}} &&
          cut.byStart.at(43).memory==cut.customers && cut.byStart.at(105).memory==cut.customers &&
          cut.byStart.at(109).memoryMode==Mode::Arc && cut.byStart.at(109).arcMemory.size()==6,
          "per-start support leaked or omitted a direct-return start");
    const Sequence repeated{1,6,3,1,6,3};
    check(Rank1Cuts::coefficient(cut,repeated,7)==2 && Rank1Cuts::coefficient(cut,repeated,0)==1 &&
          Rank1Cuts::coefficient(cut,origin,7)==0 && Rank1Cuts::coefficient(cut,origin,0)==1 &&
          Rank1Cuts::coefficient(cut,{},109)==0,"per-start repeated visits/reset");
    bool rejected=false;
    try{(void)Rank1Cuts::coefficient(cut,origin);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected,"missing start silently used a shared rule");

    // Only O now requires customer 6. Its old memory must grow monotonically;
    // the independent arc rule at start 7 must neither change nor consume O's quota.
    const Sequence changed{1,6,2},newFill{5,4,5};
    views[0].customers=changed;views[3].customers=newFill;
    std::vector<Cuts::CutDefinition> old{cut};
    o.maxStatesPerCustomer=1;o.maxActiveCuts=1;o.maxMemory=5;
    Cuts::SeparationWork small;
    const auto capped=Rank1Cuts::separate(7,views,old,o,small);
    check(capped.status==Cuts::SeparationStatus::Complete && capped.candidates.empty() &&
          capped.statistics.memoryRejected==1,"partial per-start update escaped memory cap");
    o.maxMemory=6;
    const std::vector<std::vector<double>> distances(11,std::vector<double>(11));
    for(bool aligned:{false,true}) {
        o.routeOptCandidates=aligned;o.maxBaseSize=aligned?5:4;
        Cuts::SeparationWork update;
        const auto batch=Rank1Cuts::separate(aligned?10:7,views,old,o,update,&distances);
        check(batch.status==Cuts::SeparationStatus::Complete && batch.candidates.size()==1 &&
              batch.candidates[0].violation==.5,"per-start update lost on global quota");
        const auto& grown=batch.candidates[0].definition;
        auto expected=cut.byStart;expected.at(0).memory.push_back(6);
        check(grown.id==41 && grown.byStart==expected,"update changed another start, memory mode, or ID");
        Cuts::SeparationWork shrink;
        const auto reduced=Rank1Cuts::reduceMemory(grown,views,shrink);
        check(reduced.byStart.at(0).memory==Sequence{1,2,3,4,6} &&
              reduced.byStart.at(7)==grown.byStart.at(7),"independent shrink lost support");
        for(const auto& col:views)check(Rank1Cuts::coefficient(grown,col.customers,col.startKey)==
            Rank1Cuts::coefficient(reduced,col.customers,col.startKey),"shrink changed a positive coefficient");
    }
    // An unrelated singleton already uses O's state at 6. It must block
    // expansion there even though the base itself is disjoint.
    Cuts::CutDefinition blocker{42,Cuts::CutFamily::LmSrc,{7},0,{}};
    for(const auto& [k,mode]:o.startModes) {
        auto& rule=blocker.byStart[k];rule.memoryMode=mode;
        if(mode==Mode::Node)rule.memory=k==0?Sequence{6,7}:Sequence{7};
    }
    old.push_back(blocker);o.maxActiveCuts=2;o.routeOptCandidates=false;o.maxBaseSize=4;
    Cuts::SeparationWork quota;
    const auto blocked=Rank1Cuts::separate(7,views,old,o,quota);
    check(blocked.status==Cuts::SeparationStatus::Complete && blocked.candidates.empty() &&
          blocked.statistics.stateQuotaRejected>0,"per-start state quota ignored");
    views.push_back({origin,0.,999});
    Cuts::SeparationWork invalid;
    check(Rank1Cuts::separate(7,views,old,o,invalid).status==Cuts::SeparationStatus::Error,
          "unknown start accepted on a zero-weight column");
}
void separation() {
    perStartWeighted();
    std::vector<std::vector<int>> routes{{1,2},{1,3},{2,3}};std::vector<Cuts::CutColumnView> views;
    for(const auto& r:routes)views.push_back({r,.5});Cuts::SeparationWork w;
    auto r=Rank1Cuts::separate(3,views,{}, {},w);
    check(r.status==Cuts::SeparationStatus::Complete && r.candidates.size()==1,"triangle not separated");
    check(r.candidates[0].definition.customers==std::vector<int>({1,2,3}) && r.candidates[0].violation==.5,"triangle coefficient");
    const auto work=r.statistics.work;
    for(std::size_t limit=0;limit<work;++limit){Cuts::SeparationWork limited;limited.budget.maxWork=limit;
        const auto stopped=Rank1Cuts::separate(3,views,{}, {},limited);
        check(stopped.statistics.work<=limit,"separator exceeded allowance");
        // A smaller allowance can skip optional memory optimization and still finish.
        if(stopped.status==Cuts::SeparationStatus::Partial || stopped.status==Cuts::SeparationStatus::Complete){check(stopped.candidates.size()==1,"invalid checkpoint");
            const auto& c=stopped.candidates.front();long double lhs=0;
            for(const auto& route:routes)lhs+=.5*oracle(c.definition,route);
            check(lhs-c.definition.rhs==c.violation && c.violation>.0,"unverified partial candidate");
        }else check(stopped.status==Cuts::SeparationStatus::SoftLimit && stopped.candidates.empty(),"invalid cancellation status");}
    Cuts::SeparationWork dead;dead.budget.deadline=std::chrono::steady_clock::now();
    check(Rank1Cuts::separate(3,views,{}, {},dead).status==Cuts::SeparationStatus::TimeLimit,"deadline");
    Cuts::LmSrcSeparationOptions cap;cap.maxMemory=2;Cuts::SeparationWork small;
    check(Rank1Cuts::separate(3,views,{},cap,small).candidates.empty(),"memory silently truncated");
    std::cout<<"cancel_prefixes="<<work<<'\n';
}
// Independent slow reference: literal full-column counts and paired base positions.
// It does not call production indexing, memory construction, or state transitions.
std::vector<Cuts::LmSrcCandidate> naive(int n,const std::vector<std::vector<int>>& routes,
    const std::vector<double>& weights,const std::vector<Cuts::CutDefinition>& existing,
    const Cuts::LmSrcSeparationOptions& o) {
    std::map<std::vector<int>,const Cuts::CutDefinition*> old;
    for(const auto& c:existing)if(c.family==Cuts::CutFamily::LmSrc)old[c.customers]=&c;
    std::set<std::pair<int,int>> edges;
    for(std::size_t r=0;r<routes.size();++r)if(weights[r]>o.supportTolerance)
        for(std::size_t j=1;j<routes[r].size();++j)if(routes[r][j]!=routes[r][j-1])
            edges.insert(std::minmax(routes[r][j],routes[r][j-1]));
    std::vector<Cuts::LmSrcCandidate> pool;
    auto less=[](const auto& a,const auto& b){if(a.violation!=b.violation)return a.violation>b.violation;
        if(a.definition.memory.size()!=b.definition.memory.size())return a.definition.memory.size()<b.definition.memory.size();
        return a.definition.customers<b.definition.customers;};
    auto add=[&](const std::vector<int>& c) {
        const auto it=old.find(c);const auto prior=it==old.end()?nullptr:it->second;
        if(!prior && old.size()>=o.maxActiveCuts)return;
        const std::set<int> base(c.begin(),c.end());long double full=0;
        for(std::size_t r=0;r<routes.size();++r){int count=0;for(int j:routes[r])count+=base.contains(j);full+=static_cast<long double>(weights[r])*(count/2);}
        const int rhs=int(c.size()/2);if(full-rhs<=o.violationTolerance)return;
        std::set<int> mem=base;if(prior)mem.insert(prior->memory.begin(),prior->memory.end());
        for(std::size_t r=0;r<routes.size();++r)if(weights[r]>o.supportTolerance) {
            std::vector<std::size_t> positions;for(std::size_t j=0;j<routes[r].size();++j)if(base.contains(routes[r][j]))positions.push_back(j);
            for(std::size_t j=1;j<positions.size();j+=2)for(auto p=positions[j-1]+1;p<positions[j];++p)mem.insert(routes[r][p]);
        }
        Cuts::CutDefinition cut{prior?prior->id:0,Cuts::CutFamily::LmSrc,c,rhs,{mem.begin(),mem.end()}};
        if(mem.size()>o.maxMemory || (prior && prior->memory==cut.memory))return;
        long double lhs=0;for(std::size_t r=0;r<routes.size();++r)lhs+=static_cast<long double>(weights[r])*oracle(cut,routes[r]);
        const double violation=static_cast<double>(lhs-rhs);if(violation<=o.violationTolerance)return;
        pool.push_back({cut,violation});std::sort(pool.begin(),pool.end(),less);if(pool.size()>o.maxCandidates)pool.pop_back();
    };
    for(const auto& [c,p]:old)add(c);
    for(int i=1;i<=n;++i)if(!old.contains({i}))add({i});
    for(int i=1;i<=n;++i)for(int j=i+1;j<=n;++j)for(int k=j+1;k<=n;++k)
        if(!old.contains({i,j,k}) && (n<=5 || int(edges.contains({i,j}))+int(edges.contains({i,k}))+int(edges.contains({j,k}))>=2))add({i,j,k});
    std::vector<Cuts::LmSrcCandidate> result;auto active=old.size();
    for(const auto& c:pool){if(result.size()==o.maxUpdates)break;if(!c.definition.id){if(active>=o.maxActiveCuts)continue;++active;}result.push_back(c);}
    return result;
}
void equalCandidates(const std::vector<Cuts::LmSrcCandidate>& a,const std::vector<Cuts::LmSrcCandidate>& b) {
    check(a.size()==b.size(),"naive/indexed candidate count differs");
    for(std::size_t i=0;i<a.size();++i)check(a[i].definition.id==b[i].definition.id &&
        a[i].definition.customers==b[i].definition.customers && a[i].definition.memory==b[i].definition.memory &&
        a[i].definition.rhs==b[i].definition.rhs && a[i].definition.denominator==b[i].definition.denominator &&
        a[i].definition.multipliers==b[i].definition.multipliers && a[i].violation==b[i].violation,"naive/indexed candidate differs");
}
void sparse() {
    std::mt19937 rng(20261125);std::size_t candidates=0;
    for(int trial=0;trial<1000;++trial) {
        const int n=1+rng()%12;std::vector<std::vector<int>> routes;std::vector<double> weights;
        const double choices[]{0.,.5,.25,1e-12,-1e-12,.125};
        for(int r=0,limit=1+rng()%60;r<limit;++r){routes.emplace_back();for(int j=0,len=rng()%18;j<len;++j)routes.back().push_back(1+rng()%n);weights.push_back(choices[rng()%6]);}
        std::vector<Cuts::CutDefinition> old;
        if(trial%2)old.push_back({17,Cuts::CutFamily::LmSrc,{1},0,{1}});
        if(n>=3 && trial%3==0)old.push_back({24,Cuts::CutFamily::LmSrc,{1,2,3},1,{1,2,3}});
        Cuts::LmSrcSeparationOptions o;o.maxBaseSize=3;o.optimizeMemory=false; // Frozen step-1 family/memory oracle.
        o.maxCandidates=1+rng()%20;o.maxUpdates=1+rng()%8;
        o.maxActiveCuts=old.size()+rng()%12;o.maxMemory=1+rng()%n;o.supportTolerance=trial%3?1e-8:0;
        std::vector<Cuts::CutColumnView> views;for(std::size_t j=0;j<routes.size();++j)views.push_back({routes[j],weights[j]});
        Cuts::SeparationWork w;w.budget.maxWork=100000000;
        auto r=Rank1Cuts::separate(n,views,old,o,w);check(r.status==Cuts::SeparationStatus::Complete,r.message.c_str());
        try{equalCandidates(r.candidates,naive(n,routes,weights,old,o));}catch(...){std::cerr<<"seed=20261125 trial="<<trial<<'\n';throw;}
        candidates+=r.candidates.size();
    }
    // A large zero pool must be validated once but never charged per candidate.
    std::vector<std::vector<int>> routes{{1,2},{1,3},{2,3}};routes.resize(1166,{1,2,3,4,5,6});
    std::vector<double> weights(routes.size());std::fill_n(weights.begin(),3,.5);
    std::vector<Cuts::CutColumnView> views;for(std::size_t j=0;j<routes.size();++j)views.push_back({routes[j],weights[j]});
    Cuts::SeparationWork w;auto r=Rank1Cuts::separate(100,views,{}, {},w);
    equalCandidates(r.candidates,naive(100,routes,weights,{},{}));
    check(r.statistics.zeroColumns==1163 && r.statistics.nonzeroColumns==3 && r.statistics.skippedSingletons==100,"zero/singleton statistics");
    check(r.statistics.coefficientEntries==6,"zero columns leaked into coefficient index");
    routes.back()[0]=101;Cuts::SeparationWork bad;
    auto invalid=Rank1Cuts::separate(100,views,{}, {},bad);check(invalid.status==Cuts::SeparationStatus::Error && invalid.candidates.empty(),"zero-weight invalid route escaped validation");
    std::cout<<"random_snapshots=1000 candidates="<<candidates<<" zero_pool_work="<<r.statistics.work<<'\n';
}
void partial() {
    // Retain exhaustive every-work-prefix/every-allocation coverage of the frozen
    // 1/3SRC protocol. Weighted search has its own bounded-prefix and memory tests.
    Cuts::LmSrcSeparationOptions options;options.maxBaseSize=3;options.optimizeMemory=false;
    std::vector<std::vector<int>> routes{{1,2},{1,3},{2,3},{2,4},{3,4},{1,4}};
    std::vector<Cuts::CutColumnView> views;for(const auto& r:routes)views.push_back({r,.5});
    Cuts::SeparationWork w;auto full=Rank1Cuts::separate(6,views,{},options,w);
    check(full.status==Cuts::SeparationStatus::Complete && full.candidates.size()>1,"partial fixture");
    std::size_t partials=0;
    for(std::size_t cap=0;cap<w.used;++cap) {
        Cuts::SeparationWork limited;limited.budget.maxWork=cap;auto r=Rank1Cuts::separate(6,views,{},options,limited);
        check(limited.used<=cap,"work overflow");
        if(r.status!=Cuts::SeparationStatus::Partial && r.status!=Cuts::SeparationStatus::Complete){check(r.status==Cuts::SeparationStatus::SoftLimit && r.candidates.empty(),"unverified partial");continue;}
        partials+=r.status==Cuts::SeparationStatus::Partial;check(!r.candidates.empty(),"empty Partial");std::set<std::vector<int>> seen;
        for(const auto& c:r.candidates){std::vector<int> identity{c.definition.denominator};
            for(std::size_t i=0;i<c.definition.customers.size();++i){identity.push_back(c.definition.customers[i]);identity.push_back(c.definition.multipliers.empty()?1:c.definition.multipliers[i]);}
            check(seen.insert(identity).second,"duplicate checkpoint");long double lhs=0;
            for(const auto& route:routes)lhs+=.5*oracle(c.definition,route);
            check(lhs-c.definition.rhs==c.violation && c.violation>1e-6,"partial violation");}
    }
    check(partials>0,"no verified checkpoint ever returned");
    // A retry must not inherit an interrupted pool/index.
    Cuts::SeparationWork retry;equalCandidates(Rank1Cuts::separate(6,views,{},options,retry).candidates,full.candidates);
    Cuts::SeparationWork dead;dead.budget.deadline=std::chrono::steady_clock::now();
    const auto timeout=Rank1Cuts::separate(6,views,{},options,dead);check(timeout.status==Cuts::SeparationStatus::TimeLimit && timeout.candidates.empty(),"hard deadline published checkpoint");
#if !defined(_MSC_VER) || !defined(_DEBUG)
    // One-shot failure at every observed allocation, including checkpoint copies.
    // Checked MSVC Debug iterators have noexcept internal allocation paths; do not
    // represent this Release/ASAN experiment as covering those or solver internals.
    AllocationFault::calls=0;Cuts::SeparationWork measured;
    auto good=Rank1Cuts::separate(6,views,{},options,measured);const auto points=AllocationFault::calls;
    check(good.status==Cuts::SeparationStatus::Complete,"fault baseline");
    for(std::size_t point=0;point<points;++point){Cuts::SeparationWork failed;
        AllocationFault::triggered=false;AllocationFault::remaining=static_cast<long>(point);
        const auto r=Rank1Cuts::separate(6,views,{},options,failed);AllocationFault::remaining=-1;
        check(AllocationFault::triggered && r.status==Cuts::SeparationStatus::ResourceLimit && r.candidates.empty(),"allocation failure leaked checkpoint");}
    Cuts::SeparationWork recovered;equalCandidates(Rank1Cuts::separate(6,views,{},options,recovered).candidates,full.candidates);
    std::cout<<"allocation_failure_points="<<points<<'\n';
    // Exercise the new weighted/optimized path at EVERY allocation on a bounded
    // four-customer fixture, without a quadratic all-work-prefix x all-plans run.
    // The caller's options may allocate a map sentinel on MSVC. Inject
    // faults inside separate(), not during argument construction.
    const Cuts::LmSrcSeparationOptions weightedOptions;
    Cuts::SeparationWork weightedMeasured;AllocationFault::calls=0;
    auto weighted=Rank1Cuts::separate(4,views,{},weightedOptions,weightedMeasured);const auto weightedPoints=AllocationFault::calls;
    check(weighted.status==Cuts::SeparationStatus::Complete,"weighted fault baseline");
    for(std::size_t point=0;point<weightedPoints;++point){Cuts::SeparationWork failed;
        AllocationFault::triggered=false;AllocationFault::remaining=static_cast<long>(point);
        const auto r=Rank1Cuts::separate(4,views,{},weightedOptions,failed);AllocationFault::remaining=-1;
        check(AllocationFault::triggered && r.status==Cuts::SeparationStatus::ResourceLimit && r.candidates.empty(),"weighted allocation failure leaked checkpoint");}
    Cuts::SeparationWork weightedRetry;equalCandidates(Rank1Cuts::separate(4,views,{},weightedOptions,weightedRetry).candidates,weighted.candidates);
    std::cout<<"weighted_allocation_failure_points="<<weightedPoints<<'\n';
#else
    std::cout<<"allocation_failure_points=not_exercised_MSVC_Debug\n";
#endif
    std::cout<<"all_cancel_prefixes="<<w.used<<" verified_partials="<<partials<<'\n';
}
int main(int argc,char** argv){try{const std::string s=argc>1?argv[1]:"";
    if(s=="values")values();else if(s=="memory")memory();else if(s=="memory_union")memoryUnion();else if(s=="dominance")dominance();else if(s=="separation")separation();else if(s=="validity")validity();else if(s=="sparse")sparse();else if(s=="partial")partial();else throw std::runtime_error("unknown test");
    std::cout<<"PASS "<<s<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
