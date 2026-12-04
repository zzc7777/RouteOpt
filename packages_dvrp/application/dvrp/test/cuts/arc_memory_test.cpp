// A08 independent segmented-floor oracle, carry-memory and transactional shrink.
// No solver, application pricing, production transition or coefficient in oracle().
#include "lm_src_controller.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
using namespace RouteOpt;
namespace {
using Edge=std::pair<int,int>;
using Mode=Cuts::LmMemoryMode;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
Edge edge(int a,int b){return {std::min(a,b),std::max(a,b)};}
int weight(const Cuts::CutDefinition& c,int j){
    for(std::size_t i=0;i<c.customers.size();++i)if(c.customers[i]==j)return c.multipliers.empty()?1:c.multipliers[i];
    return 0;
}
int full(const Cuts::CutDefinition& c,std::span<const int> seq){
    int sum=0;for(int j:seq)sum+=weight(c,j);return sum/c.denominator;
}
int oracle(const Cuts::CutDefinition& c,std::span<const int> seq){
    const std::set<int> nodes(c.memory.begin(),c.memory.end());
    const std::set<Edge> edges(c.arcMemory.begin(),c.arcMemory.end());
    int previous=0,sum=0,result=0;
    for(int j:seq){
        const bool keep=c.memoryMode==Mode::Node?nodes.contains(j):edges.contains(edge(previous,j));
        if(!keep){result+=sum/c.denominator;sum=0;}
        sum+=weight(c,j);previous=j;
    }
    return result+sum/c.denominator;
}
Cuts::CutDefinition triple(Mode mode){
    Cuts::CutDefinition c{1,Cuts::CutFamily::LmSrc,{1,3,5},1,{}};
    c.memoryMode=mode;if(mode==Mode::Node)c.memory=c.customers;return c;
}
std::vector<Cuts::CutColumnView> views(const std::vector<std::vector<int>>& routes,double value=.5){
    std::vector<Cuts::CutColumnView> out;for(const auto& seq:routes)out.push_back({seq,value});return out;
}
void sameDefinition(const Cuts::CutDefinition& a,const Cuts::CutDefinition& b){
    check(a.id==b.id && a.family==b.family && a.customers==b.customers && a.rhs==b.rhs &&
        a.memory==b.memory && a.numerator==b.numerator && a.denominator==b.denominator &&
        a.multipliers==b.multipliers && a.memoryMode==b.memoryMode && a.arcMemory==b.arcMemory,"definition changed unexpectedly");
}
void joined(const Cuts::CutDefinition& c,const std::vector<int>& seq){
    const int expected=oracle(c,seq);
    for(std::size_t split=1;split<seq.size();++split){
        unsigned char a=0,b=0;int ca=0,cb=0,previous=0;
        for(std::size_t i=0;i<split;++i){ca+=Rank1Cuts::advance(c,a,previous,seq[i]);previous=seq[i];}
        previous=0;
        for(std::size_t i=seq.size();i-->split;){cb+=Rank1Cuts::advance(c,b,previous,seq[i]);previous=seq[i];}
        const auto bridge=edge(seq[split-1],seq[split]);
        const bool keep=std::find(c.arcMemory.begin(),c.arcMemory.end(),bridge)!=c.arcMemory.end();
        check(ca+cb+(keep && int(a)+int(b)>=c.denominator)==expected,"reverse residue / bridge carry mismatch");
    }
}
void automaton(){
    auto c=triple(Mode::Arc);
    c.customers={1,2,3};
    const std::array<Edge,6> choices{{{1,1},{1,2},{1,3},{2,2},{2,3},{3,3}}};
    std::size_t walks=0,partitions=0;
    for(unsigned mask=0;mask<64;++mask){
        c.arcMemory.clear();for(std::size_t i=0;i<choices.size();++i)if(mask&(1u<<i))c.arcMemory.push_back(choices[i]);
        Rank1Cuts::validate(c,4);std::vector<int> seq;
        std::function<void(int)> visit=[&](int left){
            const int exact=oracle(c,seq);
            check(Rank1Cuts::coefficient(c,seq)==exact && exact<=full(c,seq),"segmented arc coefficient mismatch");
            auto reverse=seq;std::reverse(reverse.begin(),reverse.end());
            check(oracle(c,reverse)==exact,"undirected segment reversal mismatch");joined(c,seq);++walks;
            if(left)for(int j=1;j<=4;++j){seq.push_back(j);visit(left-1);seq.pop_back();}
        };visit(5);
    }
    std::mt19937 rng(804);
    for(int size:{1,3,4,5})for(const auto& plan:Rank1Cuts::defaultPlans(size)){
        c.customers.resize(size);std::iota(c.customers.begin(),c.customers.end(),1);
        c.multipliers=plan.multipliers;c.denominator=plan.denominator;
        c.rhs=std::accumulate(c.multipliers.begin(),c.multipliers.end(),0)/c.denominator;
        for(int iteration=0;iteration<128;++iteration){
            c.arcMemory.clear();for(int i=1;i<=6;++i)for(int j=i;j<=6;++j)if(rng()%2)c.arcMemory.emplace_back(i,j);
            Rank1Cuts::validate(c,6);std::vector<int> seq;
            for(int k=0;k<iteration%10;++k)seq.push_back(1+rng()%6);
            check(Rank1Cuts::coefficient(c,seq)==oracle(c,seq) && oracle(c,seq)<=full(c,seq),"weighted arc coefficient mismatch");
            joined(c,seq);++walks;
            // Same-endpoint residue compensation: one carry suffices regardless of resets.
            for(int a=0;a<c.denominator;++a)for(int b=0;b<c.denominator;++b){
                auto ra=static_cast<unsigned char>(a),rb=static_cast<unsigned char>(b);int ca=0,cb=0,previous=1;
                for(int j:seq){ca+=Rank1Cuts::advance(c,ra,previous,j);cb+=Rank1Cuts::advance(c,rb,previous,j);previous=j;}
                check(ca-cb<=(a>b?1:0),"residue dominance compensation insufficient");
            }
        }
        std::vector<int> permutation{1,2,3,4,5};
        do {for(unsigned cuts=0;cuts<16;++cuts){int lhs=0;std::size_t begin=0;
            for(std::size_t j=0;j<5;++j)if(j==4 || (cuts&(1u<<j))){
                lhs+=oracle(c,std::span<const int>(permutation).subspan(begin,j+1-begin));begin=j+1;}
            check(lhs<=c.rhs,"arc cut excludes an elementary integer partition");++partitions;
        }}while(std::next_permutation(permutation.begin(),permutation.end()));
    }
    c=triple(Mode::Arc);unsigned char residue=1;bool rejected=false;
    try{Rank1Cuts::advance(c,residue,3);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected && residue==1,"legacy transition did not reject arc mode transactionally");
    check(!Rank1Cuts::advance(c,residue,1,3) && residue==1,"missing C-to-C edge did not reset then seed");
    c.arcMemory={{1,1}};check(Rank1Cuts::coefficient(c,std::vector<int>{1,1})==1,"self-edge repeat lost");
    auto node=triple(Mode::Node);check(Rank1Cuts::key(node)==Rank1Cuts::key(c),"memory mode leaked into cut identity");
    for(int test=0;test<6;++test){auto bad=c;
        if(test==0)bad.memory={1,3,5};if(test==1)bad.arcMemory={{3,1}};
        if(test==2)bad.arcMemory={{1,3},{1,3}};if(test==3)bad.arcMemory={{0,1}};
        if(test==4)bad.arcMemory={{1,7}};if(test==5)bad.arcMemory={{3,5},{1,3}};
        bool invalid=false;try{Rank1Cuts::validate(bad,6);}catch(const std::invalid_argument&){invalid=true;}
        check(invalid,"invalid arc memory accepted");
    }
    node.arcMemory={{1,3}};rejected=false;
    try{Rank1Cuts::validate(node,6);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected,"node memory accepted arc payload");
    std::cout<<"walks="<<walks<<" integer_partitions="<<partitions<<'\n';
}
void construction(){
    std::mt19937 rng(808);std::size_t checked=0;
    for(int size:{1,3,4,5})for(const auto& plan:Rank1Cuts::defaultPlans(size))for(int repetition=0;repetition<24;++repetition){
        auto c=triple(Mode::Arc);c.customers.resize(size);std::iota(c.customers.begin(),c.customers.end(),1);
        c.multipliers=plan.multipliers;c.denominator=plan.denominator;
        c.rhs=std::accumulate(c.multipliers.begin(),c.multipliers.end(),0)/c.denominator;
        std::vector<std::vector<int>> routes{{1,1},{1,6,1},{}};
        for(int i=0;i<8;++i){std::vector<int> route;for(int j=0;j<3+i;++j)route.push_back(1+rng()%6);routes.push_back(std::move(route));}
        auto columns=views(routes);columns.back().weight=0;
        const std::vector<Edge> old{{2,6},{4,6}};
        Cuts::SeparationWork work;const auto fallback=Rank1Cuts::buildArcMemory(c,old,columns,1e-8,work);
        Cuts::SeparationWork optimized;const auto selected=Rank1Cuts::selectArcMemory(c,old,columns,1e-8,optimized);
        check(std::includes(fallback.begin(),fallback.end(),selected.begin(),selected.end()) &&
            std::includes(selected.begin(),selected.end(),old.begin(),old.end()),"arc construction lost mandatory memory");
        for(const auto& memory:{fallback,selected}){c.arcMemory=memory;Rank1Cuts::validate(c,6);
            for(const auto& col:columns)if(col.weight>1e-8){check(oracle(c,col.customers)==full(c,col.customers),"support full coefficient lost");++checked;}}
    }
    auto c=triple(Mode::Arc);const std::vector<std::vector<int>> routes{{1,2,3},{3,4,5},{1,5}};
    Cuts::SeparationWork work;c.arcMemory=Rank1Cuts::buildArcMemory(c,{},views(routes),0,work);
    check(c.arcMemory==std::vector<Edge>({{1,2},{1,5},{2,3},{3,4},{4,5}}),"base/outside carry edges differ");
    // Explicit residual carries: 2+2+2 gives two carries without ever resetting
    // before the last one; both base-to-base edges must therefore survive.
    c.customers={1,2,3,4,5};c.multipliers={2,2,2,1,1};c.denominator=3;c.rhs=2;
    const std::vector<std::vector<int>> consecutive{{1,2,3}};Cuts::SeparationWork consecutiveWork;
    c.arcMemory=Rank1Cuts::buildArcMemory(c,{},views(consecutive),0,consecutiveWork);Rank1Cuts::validate(c,6);
    check(c.arcMemory==std::vector<Edge>({{1,2},{2,3}}) && oracle(c,consecutive.front())==2,"consecutive weighted carries lost a residual connection");
    // Exact carry after customer 3 clears the need for 3-6-4; a later residual
    // crosses two more carries, including a repeated customer's self-edge.
    c.multipliers={3,3,2,2,1};c.denominator=4;c.rhs=2;
    const std::vector<std::vector<int>> residual{{1,6,2,3,6,4,5,1,1}};Cuts::SeparationWork residualWork;
    c.arcMemory=Rank1Cuts::buildArcMemory(c,{},views(residual),0,residualWork);Rank1Cuts::validate(c,6);
    check(oracle(c,residual.front())==4 && full(c,residual.front())==4 &&
        std::binary_search(c.arcMemory.begin(),c.arcMemory.end(),Edge{1,1}) &&
        !std::binary_search(c.arcMemory.begin(),c.arcMemory.end(),Edge{3,6}) &&
        !std::binary_search(c.arcMemory.begin(),c.arcMemory.end(),Edge{4,6}),"weighted exact/residual carry connection mismatch");
    std::cout<<"support_coefficients="<<checked<<" configurations=240 explicit_weighted_carries=2\n";
}
void shrink(){
    const std::vector<std::vector<int>> routes{{1,2,3},{1,4,5},{1,6,3},{1,3}};
    auto columns=views(routes);columns[1].weight=-1e-12;columns[2].weight=0;columns[3].weight=1e-15;
    auto node=triple(Mode::Node);node.memory={1,2,3,4,5,6};
    const auto saved=node;Cuts::SeparationWork work;const auto reduced=Rank1Cuts::reduceMemory(node,columns,work);
    check(reduced.memory==std::vector<int>({1,2,3,4,5}),"node shrink ignored strict signed/nonzero support");sameDefinition(node,saved);
    auto arc=triple(Mode::Arc);arc.arcMemory={{1,2},{1,3},{1,4},{1,6},{2,3},{3,6},{4,5}};
    const auto savedArc=arc;Cuts::SeparationWork arcWork;const auto small=Rank1Cuts::reduceMemory(arc,columns,arcWork);
    check(small.arcMemory==std::vector<Edge>({{1,2},{1,3},{1,4},{2,3},{4,5}}),"arc shrink ignored strict signed/nonzero support");sameDefinition(arc,savedArc);
    for(const auto& col:columns)if(col.weight!=0){
        check(oracle(node,col.customers)==oracle(reduced,col.customers),"node shrink changed existing coefficient");
        check(oracle(arc,col.customers)==oracle(small,col.customers),"arc shrink changed existing coefficient");
    }
    // Preserve CURRENT limited coefficients, not full SRC. This deliberately has a
    // nonzero full coefficient but zero old coefficient, so all useless edges go.
    arc.arcMemory={{1,2},{4,5}};const std::vector<std::vector<int>> disconnected{{1,2,6,3}};
    Cuts::SeparationWork sparseWork;auto sparse=Rank1Cuts::reduceMemory(arc,views(disconnected),sparseWork);
    check(sparse.arcMemory.empty() && full(arc,disconnected.front())==1,"shrink incorrectly demanded full coefficients");
    Cuts::SeparationWork emptyWork;check(Rank1Cuts::reduceMemory(node,{},emptyWork).memory==node.customers,"empty support did not shrink node memory to base");
    Cuts::SeparationWork emptyArc;check(Rank1Cuts::reduceMemory(arc,{},emptyArc).arcMemory.empty(),"empty support did not clear arc memory");
    std::cout<<"modes=2 signed_support=3 current_not_full=1 empty_support=2\n";
}
void limits(){
    const std::vector<std::vector<int>> routes{{1,2,3},{1,4,5},{1,6,3}};auto columns=views(routes);columns[2].weight=0;
    std::size_t stopped=0;
    for(Mode mode:{Mode::Node,Mode::Arc}){
        auto c=triple(mode);if(mode==Mode::Node)c.memory={1,2,3,4,5,6};
        else c.arcMemory={{1,2},{1,4},{1,6},{2,3},{3,6},{4,5}};
        const auto saved=c;Cuts::SeparationWork complete;const auto expected=Rank1Cuts::reduceMemory(c,columns,complete);
        for(std::size_t limit=0;limit<complete.used;++limit){Cuts::SeparationWork work;work.budget.maxWork=limit;bool threw=false;
            try{(void)Rank1Cuts::reduceMemory(c,columns,work);}catch(const Cuts::SeparationStop& e){threw=e.status==Cuts::SeparationStatus::SoftLimit;}
            check(threw && work.used<=limit,"shrink published partial result or exceeded limit");sameDefinition(c,saved);++stopped;
        }
        Cuts::SeparationWork exact;exact.budget.maxWork=complete.used;sameDefinition(Rank1Cuts::reduceMemory(c,columns,exact),expected);
        Cuts::SeparationWork expired;expired.budget.deadline=std::chrono::steady_clock::now();bool threw=false;
        try{(void)Rank1Cuts::reduceMemory(c,columns,expired);}catch(const Cuts::SeparationStop& e){threw=e.status==Cuts::SeparationStatus::TimeLimit;}
        check(threw,"shrink swallowed hard deadline");sameDefinition(c,saved);
    }
    auto arc=triple(Mode::Arc);Cuts::SeparationWork basic;
    const auto fallback=Rank1Cuts::buildArcMemory(arc,{},columns,0,basic);
    Cuts::SeparationWork noOptional;noOptional.budget.maxWork=basic.used;
    check(Rank1Cuts::selectArcMemory(arc,{},columns,0,noOptional)==fallback && noOptional.used==basic.used,"local soft limit did not return conservative fallback");
    Cuts::SeparationWork expired;expired.budget.deadline=std::chrono::steady_clock::now();bool threw=false;
    try{(void)Rank1Cuts::selectArcMemory(arc,{},columns,0,expired);}catch(const Cuts::SeparationStop& e){threw=e.status==Cuts::SeparationStatus::TimeLimit;}
    check(threw,"arc optimizer swallowed hard deadline");
    std::cout<<"shrink_cancel_prefixes="<<stopped<<" optimizer_soft_fallback=1 hard_deadlines=3\n";
}
void separation(){
    const std::vector<std::vector<int>> simple{{1,2},{1,3},{2,3}};auto columns=views(simple);
    Cuts::LmSrcSeparationOptions options;options.memoryMode=Mode::Arc;options.maxBaseSize=3;
    for(bool optimize:{false,true}){options.optimizeMemory=optimize;Cuts::SeparationWork work;
        const auto result=Rank1Cuts::separate(3,columns,{},options,work);
        check(result.status==Cuts::SeparationStatus::Complete && result.candidates.size()==1,"arc triangle not separated");
        const auto& c=result.candidates.front().definition;
        check(c.memoryMode==Mode::Arc && c.memory.empty() && c.arcMemory==std::vector<Edge>({{1,2},{1,3},{2,3}}) &&
            result.candidates.front().violation==.5,"arc triangle coefficients wrong");
    }
    const std::vector<std::vector<int>> gapped{{1,2,3},{3,4,5},{1,6,5}};auto gapColumns=views(gapped);
    for(Mode mode:{Mode::Node,Mode::Arc}){auto old=triple(mode);old.id=81;
        options.memoryMode=mode==Mode::Node?Mode::Arc:Mode::Node;options.maxActiveCuts=1;
        Cuts::SeparationWork work;const std::array<Cuts::CutDefinition,1> existing{old};
        const auto result=Rank1Cuts::separate(6,gapColumns,existing,options,work);
        check(result.status==Cuts::SeparationStatus::Complete && result.candidates.size()==1,"prior memory not strengthened");
        const auto& c=result.candidates.front().definition;
        check(c.id==81 && c.memoryMode==mode && Rank1Cuts::key(c)==Rank1Cuts::key(old),"prior mode or identity changed");
        Rank1Cuts::validate(c,6);for(const auto& col:gapColumns)check(oracle(c,col.customers)==1,"prior support not restored");
    }
    options.memoryMode=Mode::Arc;options.maxArcMemory=2;options.maxActiveCuts=16;
    Cuts::SeparationWork bounded;check(Rank1Cuts::separate(3,columns,{},options,bounded).candidates.empty(),"arc edge cap not enforced");
    options.maxArcMemory=128;Cuts::SeparationWork complete;
    const auto reference=Rank1Cuts::separate(3,columns,{},options,complete);std::size_t prefixes=0;
    for(std::size_t limit=0;limit<complete.used;++limit){Cuts::SeparationWork work;work.budget.maxWork=limit;
        const auto result=Rank1Cuts::separate(3,columns,{},options,work);check(work.used<=limit,"arc separation work exceeded");
        for(const auto& candidate:result.candidates){Rank1Cuts::validate(candidate.definition,3);double lhs=0;
            for(const auto& col:columns)lhs+=col.weight*oracle(candidate.definition,col.customers);
            check(lhs-candidate.definition.rhs>options.violationTolerance,"unverified arc checkpoint published");}
        if(!Cuts::usableLmBatch(result.status))check(result.candidates.empty(),"stopped arc batch not discarded");++prefixes;
    }
    check(reference.candidates.size()==1,"full arc separation reference missing");
    std::cout<<"new_modes=2 prior_mode_preservation=2 edge_cap=1 soft_prefixes="<<prefixes<<'\n';
}
}
int main(int argc,char** argv){
    try{if(argc!=2)throw std::runtime_error("expected automaton/construction/shrink/limits/separation");
        const std::string name=argv[1];
        if(name=="automaton")automaton();else if(name=="construction")construction();else if(name=="shrink")shrink();
        else if(name=="limits")limits();else if(name=="separation")separation();else throw std::runtime_error("unknown test");
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
     catch(const Cuts::SeparationStop&){std::cerr<<"unexpected separation stop\n";return 1;}
}
