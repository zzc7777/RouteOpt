// Independent weighted segmented-floor and integer-partition oracles.
#include "lm_src_controller.hpp"
#include "../../../../rank1_cuts/src/rank1_arc_memory.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
using namespace RouteOpt;
void check(bool x,const char* why){if(!x)throw std::runtime_error(why);}
struct Expected { std::vector<int> weights;int d; };
const std::vector<Expected> catalogue{{{1},2},{{1,1,1},2},{{2,1,1,1},3},
    {{1,1,1,1,1},2},{{1,1,1,1,1},3},{{2,2,2,1,1},3},
    {{3,3,2,2,1},4},{{2,2,1,1,1},4},{{3,1,1,1,1},4},{{3,2,2,1,1},5}};
int weight(const Cuts::CutDefinition& c,int j) {
    const auto it=std::find(c.customers.begin(),c.customers.end(),j);
    return it==c.customers.end()?0:c.multipliers.empty()?1:c.multipliers[it-c.customers.begin()];
}
int oracle(const Cuts::CutDefinition& c,const std::vector<int>& seq,int initial=0) {
    long long segment=initial,total=0;int previous=0;
    for(int j:seq){
        const std::pair<int,int> edge{std::min(previous,j),std::max(previous,j)};
        const bool keep=c.memoryMode==Cuts::LmMemoryMode::Node ?
            std::find(c.memory.begin(),c.memory.end(),j)!=c.memory.end() :
            std::find(c.arcMemory.begin(),c.arcMemory.end(),edge)!=c.arcMemory.end();
        if(!keep){total+=segment/c.denominator;segment=0;}
        segment+=weight(c,j);previous=j;
    }
    return int(total+segment/c.denominator);
}
Cuts::CutDefinition make(const Expected& e) {
    Cuts::CutDefinition c;c.family=Cuts::CutFamily::LmSrc;c.multipliers=e.weights;c.denominator=e.d;
    c.customers.resize(e.weights.size());std::iota(c.customers.begin(),c.customers.end(),1);
    c.memory=c.customers;c.rhs=std::accumulate(e.weights.begin(),e.weights.end(),0)/e.d;return c;
}
void plans() {
    std::size_t total=0;
    for(int n=1;n<=5;++n){std::set<std::pair<std::vector<int>,int>> expected,actual;
        for(auto e:catalogue)if(e.weights.size()==n){std::sort(e.weights.begin(),e.weights.end());expected.emplace(e.weights,e.d);}
        for(auto p:Rank1Cuts::defaultPlans(n)){std::sort(p.multipliers.begin(),p.multipliers.end());actual.emplace(p.multipliers,p.denominator);}
        check(actual==expected,"default catalogue differs from original table");total+=actual.size();}
    check(total==10,"incomplete default family range");
    for(const auto& e:catalogue){auto c=make(e);Rank1Cuts::validate(c,7);
        auto weights=e.weights;std::sort(weights.begin(),weights.end());
        do{c.multipliers=weights;Rank1Cuts::validate(c,7);}while(std::next_permutation(weights.begin(),weights.end()));
        for(int variant=0;variant<4;++variant){auto bad=c;
            if(variant==0)bad.multipliers.push_back(1);if(variant==1)bad.multipliers[0]=0;
            if(variant==2)bad.denominator=256;if(variant==3)++bad.rhs;
            bool caught=false;try{Rank1Cuts::validate(bad,7);}catch(const std::exception&){caught=true;}
            check(caught,"malformed weighted cut accepted");}}
    auto c=make(catalogue[1]);auto key=Rank1Cuts::key(c);c.multipliers.clear();
    check(Rank1Cuts::key(c)==key,"explicit unit weights change identity");
    c=make(catalogue[2]);key=Rank1Cuts::key(c);std::swap(c.multipliers[0],c.multipliers[1]);
    check(Rank1Cuts::key(c)!=key,"weighted customer identities merged");
}
void values() {
    std::mt19937 rng(20261126);std::size_t checks=0,suffixes=0;
    for(const auto& e:catalogue)for(int trial=0;trial<3000;++trial){auto c=make(e);
        std::shuffle(c.multipliers.begin(),c.multipliers.end(),rng);
        if(trial%2)c.memory.push_back(6);
        std::vector<int> seq(rng()%31);for(auto& j:seq)j=1+rng()%7;
        check(Rank1Cuts::coefficient(c,seq)==oracle(c,seq),"weighted segmented coefficient");
        auto full=c;full.memory={1,2,3,4,5,6,7};
        check(oracle(c,seq)<=oracle(full,seq),"finite memory exceeds full weighted coefficient");++checks;
        for(int a=0;a<c.denominator;++a)for(int b=0;b<c.denominator;++b){
            unsigned char x=static_cast<unsigned char>(a),y=static_cast<unsigned char>(b);int ac=0,bc=0;
            for(int j:seq){ac+=Rank1Cuts::advance(c,x,j);bc+=Rank1Cuts::advance(c,y,j);}
            check(ac==oracle(c,seq,a) && bc==oracle(c,seq,b),"residue/carry mismatch");
            check(ac-bc<=int(a>b),"weighted compensation insufficient");++suffixes;
        }}
    std::cout<<"seed=20261126 coefficient_checks="<<checks<<" suffix_checks="<<suffixes<<'\n';
}
void validity() {
    std::size_t count=0;
    for(const auto& e:catalogue){auto c=make(e);c.memory={1,2,3,4,5};
        std::vector<int> permutation{1,2,3,4,5};
        do{for(unsigned breaks=0;breaks<16;++breaks){int lhs=0;std::vector<int> route;
            for(int j=0;j<5;++j){route.push_back(permutation[j]);if(j==4 || (breaks&(1u<<j))){lhs+=oracle(c,route);route.clear();}}
            check(lhs<=c.rhs,"weighted cut excludes an integer partition");++count;
        }}while(std::next_permutation(permutation.begin(),permutation.end()));}
    std::cout<<"integer_partition_checks="<<count<<'\n';
}
std::vector<int> independentMemory(const Cuts::CutDefinition& cut,const std::vector<std::vector<int>>& routes,
    const std::vector<double>& values,double tolerance) {
    std::set<int> memory(cut.customers.begin(),cut.customers.end());
    for(std::size_t r=0;r<routes.size();++r)if(values[r]>tolerance){
        std::vector<std::size_t> position;std::vector<int> prefix;int sum=0,lastCarry=-1;
        for(std::size_t j=0;j<routes[r].size();++j)if(int v=weight(cut,routes[r][j])){
            if((sum+v)/cut.denominator>sum/cut.denominator)lastCarry=int(position.size());
            sum+=v;position.push_back(j);prefix.push_back(sum);}
        for(int j=0;j<lastCarry;++j)if(prefix[j]%cut.denominator)
            for(auto p=position[j]+1;p<position[j+1];++p)memory.insert(routes[r][p]);
    }
    return {memory.begin(),memory.end()};
}
std::vector<int> independentKey(const Cuts::CutDefinition& c){std::vector<int> k{c.denominator};
    for(int j:c.customers){k.push_back(j);k.push_back(weight(c,j));}return k;}
void routeOptSeparation() {
    // Disjoint fractional covers: weighted 4-row (2/3 violation), 5-row
    // (1/2), a triangle needing memory through 13, an ng repeat and a
    // second triangle. Two starts may have the same sequence; each column
    // contributes its own weight and starts with zero residue, even empty.
    constexpr int n=18;
    constexpr double tiny=0x1p-40;
    const std::vector<std::vector<int>> routes{
        {1,2},{1,3},{1,4},{2,3,4},
        {6,7,8,9},{5,7,8,9},{5,6,8,9},{5,6,7,9},{5,6,7,8},
        {10,13,11},{11,12},{10,12},{13},
        {14,15,14},{15},{14,15,14},{14},
        {16,17},{16,17},{16,18},{17,18},{},{1,5,18}};
    const std::vector<double> values{1./3,1./3,1./3,2./3,
        .25,.25,.25,.25,.25, .5,.5,.5,.5, .5,.5+tiny,-tiny,2*tiny,
        .25,.25,.5,.5,.75,0};
    std::vector<Cuts::CutColumnView> views;
    for(std::size_t r=0;r<routes.size();++r)views.push_back({routes[r],values.at(r)});
    std::vector<std::vector<double>> distances(n+1,std::vector<double>(n+1));
    for(int i=0;i<=n;++i)for(int j=0;j<=n;++j)distances[i][j]=std::abs(i-j);
    using Mode=Cuts::LmMemoryMode;
    using Status=Cuts::SeparationStatus;
    for(auto mode:{Mode::Node,Mode::Arc}){
        Cuts::LmSrcSeparationOptions o;o.routeOptCandidates=true;o.maxBaseSize=5;o.memoryMode=mode;
        o.maxCandidates=o.maxUpdates=250;o.smallFamilyUpdates=150;o.maxActiveCuts=1998;
        o.maxStatesPerCustomer=127;
        Cuts::CutDefinition old{73,Cuts::CutFamily::LmSrc,{10,11,12},1,{10,11,12}};
        if(mode==Mode::Node){old.memoryMode=Mode::Arc;old.memory.clear();old.arcMemory={{10,12},{11,12}};}
        auto run=[&](Cuts::SeparationWork& w){
            return Rank1Cuts::separate(n,views,{&old,1},o,w,&distances);
        };
        auto audit=[&](const Cuts::LmSrcSeparationResult& result,bool complete){
            std::set<std::vector<int>> seen;
            bool repeat=false,triangle=false,four=false,five=false,updated=false;
            for(const auto& candidate:result.candidates){
                const auto& c=candidate.definition;
                check(seen.insert(independentKey(c)).second,"duplicate aligned weighted identity");
                check(c.memoryMode==(c.id?old.memoryMode:mode),"new or inherited memory mode changed");
                if(c.id){
                    check(c.id==old.id && independentKey(c)==independentKey(old),"old cut identity changed");
                    check(oracle(old,routes[9])==0 && oracle(c,routes[9])==1,"missing old memory upgrade");
                    updated=true;
                }
                int total=0;for(int j:c.customers){check(j>=1 && j<=n,"start/depot in base");total+=weight(c,j);}
                check(c.rhs==total/c.denominator,"invalid aligned rhs");
                long double lhs=0;
                for(std::size_t r=0;r<routes.size();++r){
                    const int coefficient=oracle(c,routes[r]);int sum=0;
                    for(int j:routes[r])sum+=weight(c,j);
                    check(coefficient<=sum/c.denominator,"aligned memory coefficient exceeds full");
                    if(values[r]>o.supportTolerance)check(coefficient==sum/c.denominator,"lost support coefficient");
                    lhs+=static_cast<long double>(values[r])*coefficient;
                }
                check(lhs-c.rhs>o.violationTolerance && std::abs(lhs-c.rhs-candidate.violation)<1e-13L,
                    "unverified aligned violation or dropped signed column");
                repeat|=c.customers==std::vector<int>{14};
                triangle|=c.customers==std::vector<int>{16,17,18};
                four|=c.customers==std::vector<int>{1,2,3,4};
                five|=c.customers==std::vector<int>{5,6,7,8,9};
            }
            if(complete)check(updated && repeat && triangle && four && five,"aligned family or old update missing");
        };
        Cuts::SeparationWork w;w.budget.maxWork=100000000;
        const auto result=run(w);check(result.status==Status::Complete,result.message.c_str());audit(result,true);
        const auto& s=result.statistics;
        check(s.highSeeds && s.highEvaluations && s.highPermutations,"aligned high-order discovery bypassed");
        for(std::size_t cap:{std::size_t(0),w.used/2,w.used-1}){
            Cuts::SeparationWork limited;limited.budget.maxWork=cap;const auto r=run(limited);
            check(limited.used<=cap,"aligned separator exceeded budget");
            if(r.status==Status::Partial || r.status==Status::Complete){
                check(!r.candidates.empty(),"empty aligned checkpoint");audit(r,r.status==Status::Complete);
            }else check(r.status==Status::SoftLimit && r.candidates.empty(),"invalid aligned interruption");
        }
        Cuts::SeparationWork dead;dead.budget.deadline=std::chrono::steady_clock::now();
        const auto stopped=run(dead);
        check(stopped.status==Status::TimeLimit && stopped.candidates.empty(),"aligned hard deadline leak");
        std::cout<<"aligned_seeds="<<s.highSeeds<<" evaluations="<<s.highEvaluations
                 <<" permutations="<<s.highPermutations<<" moves="<<s.highMoves<<'\n';
    }
}
void alignedArcMemoryCases() {
    using Routes=std::vector<std::vector<int>>;
    using Edges=std::vector<std::pair<int,int>>;
    auto run=[](const Routes& routes,const Edges& old,Cuts::SeparationWork& work,std::size_t plan=1) {
        auto cut=make(catalogue.at(plan));
        cut.memoryMode=Cuts::LmMemoryMode::Arc;
        cut.memory.clear();
        std::vector<Cuts::CutColumnView> views;
        for(const auto& seq:routes)views.push_back({seq,.25});
        auto result=Rank1Cuts::alignedArcMemory(cut,old,views,work);
        if(result) {
            check(std::includes(result->begin(),result->end(),old.begin(),old.end()),"lost inherited arc");
            cut.arcMemory=*result;
            for(const auto& seq:routes) {
                int sum=0;
                for(int v:seq)sum+=weight(cut,v);
                check(oracle(cut,seq)==sum/cut.denominator,"arc DP lost full coefficient");
            }
        }
        return result;
    };
    auto expect=[&](const Routes& routes,const Edges& old,const Edges& expected,std::size_t plan=1) {
        Cuts::SeparationWork work;
        work.budget.maxWork=100000000;
        const auto result=run(routes,old,work,plan);
        check(result && *result==expected,"unexpected RouteOpt directed plan or canonical edge set");
    };
    expect({{1,4,2,3}}, {}, {{2,3}}); // Shorter second interval.
    expect({{1,2,3}}, {}, {{1,2}}); // First minimum wins.
    expect({{3,2,1}}, {{1,2},{8,9}}, {{1,2},{8,9}}); // Reuse either orientation.
    expect({{1,2,3},{2,3,1}}, {}, {{2,3}}); // Global optimum, not two greedy choices.
    // Prematurely folding the directions would make just one edge sufficient.
    expect({{1,2,3},{3,2,1}}, {}, {{1,2},{2,3}});
    expect({{1,2,1,2}}, {}, {{1,2}}); // Repeated ng visits: coefficient two.
    expect({{2,5,3,4}}, {}, {{2,5},{3,4},{3,5}},2); // Three unit weights / 3.
    expect({{1,4}}, {}, {{1,4}},2); // (2+1)/3.

    std::vector<int> walk;
    for(int j=0;j<15;++j)walk.push_back(1+j%2);
    expect({walk},{},{{1,2}});
    walk.push_back(2);
    Cuts::SeparationWork lengthLimit;
    check(!run({{1,2},walk},{},lengthLimit),"16-hit ng column silently omitted");

    // One row, two disjoint plans of 64 directed arcs. The 129th free arc
    // must reject the candidate before the minimum-union DP.
    std::vector<int> path{1};
    for(int j=4;j<=66;++j)path.push_back(j);
    path.push_back(2);
    for(int j=67;j<=129;++j)path.push_back(j);
    path.push_back(3);
    Cuts::SeparationWork arcLimit;
    const auto boundary=run({path},{},arcLimit);
    check(boundary && boundary->size()==64,"128 undetermined arcs should fit");
    path.insert(path.end()-1,130);
    check(!run({path},{},arcLimit),"129 undetermined arcs should reject");

    // Each independent row doubles the number of incomparable directed unions.
    Routes alternatives;
    for(int i=0;i<10;++i)alternatives.push_back({1,100+2*i,2,101+2*i,3});
    Cuts::SeparationWork labels;
    labels.budget.maxWork=10000000;
    const auto fitted=run(alternatives,{},labels);
    check(fitted && fitted->size()==20,"1024 unions should fit");
    alternatives.push_back({1,120,2,121,3});
    check(!run(alternatives,{},labels),"more than 1024 unions should reject");

    const Routes small{{1,2,3},{2,3,1}};
    const Edges old{{8,9}};
    Cuts::SeparationWork full;
    const auto reference=run(small,old,full);
    for(const auto limit:{std::size_t(0),full.used/2,full.used-1}) {
        Cuts::SeparationWork interrupted;
        interrupted.budget.maxWork=limit;
        bool cancelled=false;
        try{(void)run(small,old,interrupted);}
        catch(const Cuts::SeparationStop& stop){cancelled=stop.status==Cuts::SeparationStatus::SoftLimit;}
        check(cancelled && interrupted.used==limit,"arc work cancellation not propagated");
    }
    Cuts::SeparationWork expired;
    expired.budget.deadline=std::chrono::steady_clock::now();
    bool timedOut=false;
    try{(void)run(small,old,expired);}
    catch(const Cuts::SeparationStop& stop){timedOut=stop.status==Cuts::SeparationStatus::TimeLimit;}
    check(timedOut && old==Edges{{8,9}},"arc deadline or inherited memory changed");
    Cuts::SeparationWork retry;
    check(reference && run(small,old,retry)==reference,"arc retry after cancellation differs");
}
void separation() {
    alignedArcMemoryCases();
    routeOptSeparation();
    std::mt19937 rng(20261126);std::size_t verified=0,high=0;
    for(int t=0;t<100;++t){const int n=5+t%2;
        std::vector<std::vector<int>> routes;std::vector<double> values;
        for(int r=0;r<25;++r){routes.emplace_back(rng()%15);for(auto& j:routes.back())j=1+rng()%n;
            values.push_back(r%7==0?0.:r%11==0?-1e-12:double(1+rng()%10)/20);}
        std::vector<Cuts::CutColumnView> views;for(std::size_t r=0;r<routes.size();++r)views.push_back({routes[r],values[r]});
        Cuts::LmSrcSeparationOptions o;o.maxBaseSize=5;o.optimizeMemory=false;o.maxCandidates=o.maxUpdates=o.maxActiveCuts=2000;
        Cuts::SeparationWork work;work.budget.maxWork=100000000;
        auto result=Rank1Cuts::separate(n,views,{},o,work);check(result.status==Cuts::SeparationStatus::Complete,result.message.c_str());
        std::map<std::vector<int>,std::pair<std::vector<int>,double>> expected,actual;
        for(unsigned mask=1;mask<(1u<<n);++mask){std::vector<int> base;
            for(int j=0;j<n;++j)if(mask&(1u<<j))base.push_back(j+1);
            for(const auto& plan:catalogue)if(plan.weights.size()==base.size()){
                auto c=make(plan);c.customers=base;std::sort(c.multipliers.begin(),c.multipliers.end());
                do{c.memory=independentMemory(c,routes,values,o.supportTolerance);long double lhs=0;
                    for(std::size_t r=0;r<routes.size();++r)lhs+=static_cast<long double>(values[r])*oracle(c,routes[r]);
                    if(lhs-c.rhs>o.violationTolerance)expected[independentKey(c)]={c.memory,double(lhs-c.rhs)};
                }while(std::next_permutation(c.multipliers.begin(),c.multipliers.end()));
            }}
        for(const auto& item:result.candidates){const auto& c=item.definition;actual[independentKey(c)]={c.memory,item.violation};++verified;if(c.customers.size()>3)++high;}
        check(actual==expected,"automatic weighted separator differs from exhaustive independent scan");
    }
    check(high>1000,"higher-order candidates not exercised");
    std::cout<<"seed=20261126 snapshots=100 verified_candidates="<<verified<<" higher_order="<<high<<'\n';
}
void limits() {
    std::vector<std::vector<int>> routes{{1,2},{1,3},{2,3},{1,4,5},{2,4,5},{3,4,5}};
    std::vector<Cuts::CutColumnView> views;for(const auto& r:routes)views.push_back({r,.5});
    Cuts::LmSrcSeparationOptions o;o.maxBaseSize=5;Cuts::SeparationWork unlimited;
    auto full=Rank1Cuts::separate(5,views,{},o,unlimited);check(full.status==Cuts::SeparationStatus::Complete,"full weighted search");
    std::size_t partials=0;
    for(std::size_t cap=0;cap<unlimited.used;cap+=1+unlimited.used/250){Cuts::SeparationWork w;w.budget.maxWork=cap;
        const auto r=Rank1Cuts::separate(5,views,{},o,w);check(w.used<=cap,"weighted search exceeds work cap");
        check(r.status==Cuts::SeparationStatus::SoftLimit || r.status==Cuts::SeparationStatus::Partial || r.status==Cuts::SeparationStatus::Complete,"invalid weighted cancellation status");
        if(r.status==Cuts::SeparationStatus::Partial || r.status==Cuts::SeparationStatus::Complete){partials+=r.status==Cuts::SeparationStatus::Partial;for(const auto& c:r.candidates){long double lhs=0;for(const auto& route:routes)lhs+=.5*oracle(c.definition,route);
            check(double(lhs-c.definition.rhs)==c.violation && c.violation>o.violationTolerance,"unverified weighted partial");}}
        else check(r.candidates.empty(),"unusable weighted batch published");}
    Cuts::SeparationWork deadline;deadline.budget.deadline=std::chrono::steady_clock::now();
    auto stopped=Rank1Cuts::separate(5,views,{},o,deadline);check(stopped.status==Cuts::SeparationStatus::TimeLimit && stopped.candidates.empty(),"weighted deadline leak");
    // Same base with two weight assignments must remain two independent prior identities.
    auto one=make(catalogue[2]),two=one;one.id=7;two.id=8;std::swap(two.multipliers[0],two.multipliers[1]);
    std::vector<Cuts::CutDefinition> prior{one,two};Cuts::SeparationWork repeat;
    auto again=Rank1Cuts::separate(5,views,prior,o,repeat);check(again.status==Cuts::SeparationStatus::Complete,"weighted prior identities collided");
    check(partials>10,"weighted partial checkpoint not exercised");std::cout<<"weighted_work="<<unlimited.used<<" partials="<<partials<<'\n';
}
void balance() {
    std::vector<std::vector<int>> routes{{1,2,3,4,5,1,2,3,4,5}};
    std::vector<Cuts::CutColumnView> views{{routes[0],1.0}};
    Cuts::LmSrcSeparationOptions all;all.maxCandidates=all.maxUpdates=all.maxActiveCuts=2000;
    all.optimizeMemory=false;Cuts::SeparationWork complete;
    auto full=Rank1Cuts::separate(5,views,{},all,complete);
    check(full.status==Cuts::SeparationStatus::Complete,"balance full scan interrupted");
    std::map<std::vector<int>,double> reference;for(const auto& c:full.candidates)reference[independentKey(c.definition)]=c.violation;
    std::size_t cases=0;
    for(std::size_t pool:{2,4,8,16})for(std::size_t batch:{1,2,4,8})for(std::size_t active:{1,2,4,8}) {
        auto o=all;o.maxCandidates=pool;o.maxUpdates=batch;o.maxActiveCuts=active;
        Cuts::SeparationWork w;auto r=Rank1Cuts::separate(5,views,{},o,w);
        check(r.status==Cuts::SeparationStatus::Complete,"balanced small quota interrupted");
        const auto expected=std::min({pool,batch,active});check(r.candidates.size()==expected,"balanced slots not filled");
        std::size_t small=0;std::set<std::vector<int>> keys;
        for(const auto& c:r.candidates){auto k=independentKey(c.definition);check(keys.insert(k).second,"duplicate balanced identity");
            check(reference.contains(k) && reference.at(k)==c.violation && oracle(c.definition,routes[0])-c.definition.rhs==c.violation,"balanced coefficient/violation mismatch");
            small+=c.definition.customers.size()<=3;}
        check(small==expected/2+expected%2,"small/high reserved opportunities not preserved");++cases;
    }
    auto prior=make(catalogue[0]);prior.id=77;prior.memory={1,2,3,4,5};
    Cuts::LmSrcSeparationOptions o;o.maxCandidates=4;o.maxUpdates=8;o.maxActiveCuts=3;o.optimizeMemory=false;
    Cuts::SeparationWork existing;auto r=Rank1Cuts::separate(5,views,{&prior,1},o,existing);
    check(r.status==Cuts::SeparationStatus::Complete && r.candidates.size()==2,"active quota not accounted for in balancing");
    check((r.candidates[0].definition.customers.size()<=3)!=(r.candidates[1].definition.customers.size()<=3),"active quota starves family");
    o.maxBaseSize=3;Cuts::SeparationWork a,b;auto balanced=Rank1Cuts::separate(5,views,{},o,a);
    o.balancedSelection=false;auto unbalanced=Rank1Cuts::separate(5,views,{},o,b);
    check(balanced.candidates.size()==unbalanced.candidates.size(),"small-only option changes count");
    for(std::size_t i=0;i<balanced.candidates.size();++i)check(independentKey(balanced.candidates[i].definition)==independentKey(unbalanced.candidates[i].definition),"small-only option changes selection");
    std::cout<<"balanced_quota_cases="<<cases<<'\n';
}
void memory() {
    // A three-row cut: preserving visits 2--3 needs one extra node, whereas
    // always preserving 1--2 uses two. Both give the same support coefficient.
    auto cut=make(catalogue[1]);std::vector<std::vector<int>> routes{{1,4,5,2,6,3}};
    std::vector<Cuts::CutColumnView> views{{routes[0],.5}};Cuts::SeparationWork baseWork,selectedWork;
    auto baseline=Rank1Cuts::buildMemory(cut,{},views,0,baseWork);
    auto selected=Rank1Cuts::selectMemory(cut,{},views,0,selectedWork);
    check(baseline==std::vector<int>({1,2,3,4,5}) && selected==std::vector<int>({1,2,3,6}),"alternative node-memory plan not selected");
    std::mt19937 rng(20261126);std::size_t verified=0;
    for(const auto& e:catalogue)for(int t=0;t<100;++t){auto c=make(e);
        std::shuffle(c.multipliers.begin(),c.multipliers.end(),rng);
        std::vector<std::vector<int>> sequences(1+t%2);std::vector<double> values;
        std::vector<Cuts::CutColumnView> columns;
        for(auto& seq:sequences){seq.resize(3+rng()%9);for(auto& j:seq)j=1+rng()%8;values.push_back(.5);}
        for(const auto& seq:sequences)columns.push_back({seq,.5});
        std::vector<int> old=t%3?std::vector<int>{}:std::vector<int>{8};
        Cuts::SeparationWork a,b;a.budget.maxWork=b.budget.maxWork=100000000;
        auto basic=Rank1Cuts::buildMemory(c,old,columns,0,a);auto optimized=Rank1Cuts::selectMemory(c,old,columns,0,b);
        check(optimized.size()<=basic.size() && std::includes(optimized.begin(),optimized.end(),old.begin(),old.end()),"memory grows or loses inherited nodes");
        c.memory=optimized;auto full=c;full.memory={1,2,3,4,5,6,7,8};
        for(const auto& seq:sequences){check(oracle(c,seq)==oracle(full,seq),"selected memory loses full support coefficient");++verified;}
        // Exhaust all memory subsets independently. Short two-route cases are below
        // plan/enumeration quotas, so the joint segment selection must be minimal.
        std::size_t minimum=8;
        for(unsigned mask=0;mask<256;++mask){auto trial=c;trial.memory.clear();for(int j=1;j<=8;++j)if(mask&(1u<<(j-1)))trial.memory.push_back(j);
            if(!std::includes(trial.memory.begin(),trial.memory.end(),c.customers.begin(),c.customers.end()) || !std::includes(trial.memory.begin(),trial.memory.end(),old.begin(),old.end()))continue;
            bool okay=true;for(const auto& seq:sequences)okay&=oracle(trial,seq)==oracle(full,seq);
            if(okay)minimum=std::min(minimum,trial.memory.size());}
        check(optimized.size()==minimum,"short memory choice not minimum union");
    }
    // Local memory-search exhaustion may fall back, never exceed the parent budget.
    for(std::size_t cap=baseWork.used;cap<selectedWork.used+20;++cap){Cuts::SeparationWork w;w.budget.maxWork=cap;
        auto m=Rank1Cuts::selectMemory(cut,{},views,0,w);check(w.used<=cap,"local memory allowance double-count/overflow");
        auto c=cut;c.memory=m;check(oracle(c,routes[0])==1,"memory cancellation returned invalid coefficient");}
    // Twenty binary route plans exceed the 4096 joint-plan cap. The greedy
    // fallback should share node 9 rather than keep twenty distinct gap nodes.
    std::vector<std::vector<int>> many;for(int i=0;i<20;++i)many.push_back({1,40+i,2,9,3});
    std::vector<Cuts::CutColumnView> manyViews;for(const auto& seq:many)manyViews.push_back({seq,.05});
    Cuts::SeparationWork greedy;auto shared=Rank1Cuts::selectMemory(cut,{30},manyViews,0,greedy);
    check(shared==std::vector<int>({1,2,3,9,30}),"joint-plan cap did not use shared-memory greedy fallback");
    auto chosen=cut;chosen.memory=shared;for(const auto& seq:many)check(oracle(chosen,seq)==1,"greedy memory loses coefficient");
    // Long non-elementary walks can exhaust local search. The conservative
    // fallback must still preserve every full coefficient, without a partial M.
    std::vector<int> longWalk;for(int j=0;j<100;++j){longWalk.push_back(1+j%3);longWalk.push_back(40+j%20);}
    std::vector<Cuts::CutColumnView> longViews{{longWalk,1.0}};Cuts::SeparationWork longWork;
    chosen.memory=Rank1Cuts::selectMemory(cut,{},longViews,0,longWork);
    check(oracle(chosen,longWalk)==50 && longWork.used<=longWork.budget.maxWork,"long memory plan/fallback invalid");
    std::vector<int> deepWalk;for(int j=0;j<1800;++j){deepWalk.push_back(1+j%3);deepWalk.push_back(40+j%20);}
    std::vector<Cuts::CutColumnView> deepViews{{deepWalk,1.0}};Cuts::SeparationWork deepWork;
    chosen.memory=Rank1Cuts::selectMemory(cut,{},deepViews,0,deepWork);
    check(oracle(chosen,deepWalk)==900 && deepWork.used<=deepWork.budget.maxWork,"deep ng memory fallback invalid");
    std::vector<std::vector<int>> deepSupport(300,std::vector<int>{1,4,2});
    std::vector<Cuts::CutColumnView> deepSupportViews;for(const auto& seq:deepSupport)deepSupportViews.push_back({seq,.001});
    Cuts::SeparationWork deepSupportWork;chosen.memory=Rank1Cuts::selectMemory(cut,{},deepSupportViews,0,deepSupportWork);
    for(const auto& seq:deepSupport)check(oracle(chosen,seq)==1,"deep support greedy fallback invalid");
    std::cout<<"seed=20261126 weighted_memory_support_checks="<<verified<<'\n';
}
void stateQuota() {
    const std::vector<std::vector<int>> routes{{1,2,3,4,5,1,2,3,4,5},{1,4,2,5,3}};
    std::vector<Cuts::CutColumnView> views;for(const auto& route:routes)views.push_back({route,.5});
    auto count=[](const std::vector<Cuts::CutDefinition>& cuts){std::vector<std::size_t> counts(6);
        for(const auto& c:cuts){std::set<int> vertices(c.customers.begin(),c.customers.end());
            vertices.insert(c.memory.begin(),c.memory.end());for(auto [i,j]:c.arcMemory){vertices.insert(i);vertices.insert(j);}
            for(int j:vertices)++counts.at(j);}return counts;};
    std::size_t rejected=0,verified=0;
    for(auto mode:{Cuts::LmMemoryMode::Node,Cuts::LmMemoryMode::Arc})for(std::size_t quota:{1,2,4})for(bool inherited:{false,true}) {
        Cuts::LmSrcSeparationOptions o;o.memoryMode=mode;o.maxUpdates=32;o.maxActiveCuts=64;
        o.maxStatesPerCustomer=quota;o.optimizeMemory=false;
        std::vector<Cuts::CutDefinition> prior;
        if(inherited){auto a=make(catalogue[1]),b=make(catalogue[2]);a.id=7;b.id=9;
            a.memoryMode=b.memoryMode=mode;
            if(mode==Cuts::LmMemoryMode::Arc){a.memory.clear();b.memory.clear();}
            prior={a,b};}
        const auto before=count(prior);Cuts::SeparationWork work;work.budget.maxWork=100000000;
        auto result=Rank1Cuts::separate(5,views,prior,o,work);
        check(result.status==Cuts::SeparationStatus::Complete,"state quota discovery interrupted");
        rejected+=result.statistics.stateQuotaRejected;
        auto after=prior;
        for(const auto& candidate:result.candidates){const auto& c=candidate.definition;
            auto found=std::find_if(after.begin(),after.end(),[&](const auto& old){return c.id && c.id==old.id;});
            if(found==after.end())after.push_back(c);else *found=c;++verified;}
        const auto counts=count(after);
        for(std::size_t j=1;j<counts.size();++j)check(counts[j]<=std::max(before[j],quota),"per-customer states exceed quota");
        check(prior.size()==(inherited?2:0),"state selector mutates inherited cuts");
    }
    check(rejected>0 && verified>0,"state quota did not affect candidate selection");
    std::cout<<"state_quota_cases=12 selection_rejections="<<rejected<<" verified_candidates="<<verified<<'\n';
}
int main(int argc,char** argv){try{const std::string mode=argc>1?argv[1]:"";
    if(mode=="plans")plans();else if(mode=="values")values();else if(mode=="validity")validity();else if(mode=="separation")separation();else if(mode=="limits")limits();else if(mode=="memory")memory();else if(mode=="balance")balance();else if(mode=="state_quota")stateQuota();
    else throw std::runtime_error("unknown case");std::cout<<"PASS "<<mode<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
