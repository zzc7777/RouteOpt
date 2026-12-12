#include "cut_test_support.hpp"
#include "rcc_controller.hpp"
#include <iostream>
using namespace CutTest;
using namespace RouteOpt;
namespace {
template<class F>void rejects(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}check(rejected,"expected input rejection");}
void historyConversion() {
    auto s=sample();s.originStart.remainingCapacity=6;
    s.customers.push_back({17,{0,0},1,0,90,0});s.customers.push_back({27,{0,0},1,0,90,0});
    const auto data=std::make_shared<const StageData>(s);
    Cuts::CutId next=1;
    auto rcc=appendRccCuts(data,{},{{5,3}},next);
    Cuts::LmSrcSpec prior{{17},{}};prior.memoryMode=Cuts::LmMemoryMode::Arc;prior.arcMemory={{17,27}};
    auto state=appendLmSrcCuts(data,rcc,{prior,{{3,5,8},{3,5,8}},{{3,5,8,17},{3,5,8,17},{2,1,1,1},3}},next);
    using History=std::deque<std::vector<StageRoute>>;
    using Edges=std::vector<std::pair<int,int>>;
    const std::vector<StageRoute> a{{0,{3,17,27,5,8}},{3,{}},{42,{}}};
    const std::vector<StageRoute> b{{0,{3,17,27,5}},{3,{8}},{42,{}}};
    auto first=convertLmSrcHistoryToArc(data,state,History{a});
    check(first!=state && first->definitions[2].arcMemory==Edges{{2,3}},"expected the short second connection, not the first carry");
    auto both=convertLmSrcHistoryToArc(data,state,History{a,b});
    check(both!=state && both->revision==state->revision+1 && both->definitions.size()==4,"not a single atomic conversion");
    check(both->definitions[2].arcMemory==Edges{{1,4},{2,3},{2,5},{4,5}},"lost earlier batch or concatenated vehicles");
    auto reverse=convertLmSrcHistoryToArc(data,state,History{b,a});
    check(reverse!=state && reverse->definitions[2].arcMemory==Edges{{1,4},{2,5},{4,5}},"history flattened or visited out of order");
    check(oracleCut({42,{8,5}},*both,both->definitions[2])==1 &&
          oracleCut({42,{8,5}},*reverse,reverse->definitions[2])==0,"unexpected unseen-column coefficient");
    check(both->definitions[0].customers==state->definitions[0].customers &&
          both->definitions[1].arcMemory==state->definitions[1].arcMemory,"changed RCC or pre-existing arc memory");
    for(std::size_t j:{2u,3u}) {
        const auto& row=both->definitions[j];
        check(row.id==state->definitions[j].id && row.memory.empty() && row.memoryMode==Cuts::LmMemoryMode::Arc,
              "changed cut identity or failed to clear node memory");
        for(const auto& batch:History{a,b})for(const auto& route:batch)
            check(oracleCut(route,*both,row)==(route.startKey==0?1:0),"full coefficient not preserved on support");
    }
    auto repeated=b;repeated.front().customerSequence={3,17,3,5};
    auto repeatedState=convertLmSrcHistoryToArc(data,state,History{a,repeated});
    check(repeatedState!=state && oracleCut(repeated.front(),*repeatedState,repeatedState->definitions[3])==2,
          "repeated weighted base visit lost in conversion");
    auto oversized=a;oversized.front().customerSequence.assign(16,3);
    check(convertLmSrcHistoryToArc(data,state,History{a,oversized})==state,"published partial memory after local limit");
    check(convertLmSrcHistoryToArc(data,state,{})==state && convertLmSrcHistoryToArc(data,both,History{a})==both,
          "converted missing history or converted a second time");
    Cuts::SeparationBudget budget;budget.maxWork=1;
    check(convertLmSrcHistoryToArc(data,state,History{a,b},budget)==state,"partial conversion after work limit");
    budget.deadline=std::chrono::steady_clock::now();bool stopped=false;
    try{convertLmSrcHistoryToArc(data,state,History{a},budget);}
    catch(const Cuts::SeparationStop& e){stopped=e.status==Cuts::SeparationStatus::TimeLimit;}
    check(stopped && state->definitions[2].memoryMode==Cuts::LmMemoryMode::Node,"deadline swallowed or original mutated");
    rejects([&]{auto wrong=a;wrong[0].startKey=91;convertLmSrcHistoryToArc(data,state,History{wrong});});
}
void values() {
    historyConversion();
    auto s=sample();s.originStart.remainingCapacity=3;
    auto data=std::make_shared<const StageData>(s);Cuts::CutId id=11;
    auto state=appendRccCuts(data,{},{{5,3},{8},{8,3,5}},id);validateCutState(*state,*data);
    check(state->revision==1 && state->definitions[0].id==11 && id==14,"identity allocation");
    check(state->definitions[0].customers==std::vector<int>({1,2}),"dense index conversion");
    check(state->definitions[0].rhs==1 && state->definitions[1].rhs==0,"integer rhs");
    for(auto route:std::vector<StageRoute>{{0,{3,5}},{3,{3,5,3}},{42,{}},{0,{3,8,5}},{0,{3}}}) {
        auto actual=evaluateCuts(*state,route);std::map<Cuts::CutId,int> map(actual.begin(),actual.end());
        const Sets sets{{3,5},{8},{3,5,8}};
        for(std::size_t j=0;j<sets.size();++j)check(map[state->definitions[j].id]==internal(route,sets[j]),"RCC count mismatch");
    }
    auto same=appendRccCuts(data,state,{{3,5}},id);check(same==state && id==14,"duplicate state must not change");
    auto next=appendRccCuts(data,state,{{3,8}},id);check(next!=state && next->revision==2 && state->definitions.size()==3,"immutable update");
    auto sibling=appendRccCuts(data,state,{{5,8}},id);check(sibling->definitions.back().id!=next->definitions.back().id,"sibling reuses cut ID");
    rejects([&]{auto other=std::make_shared<const StageData>(s);validateCutState(*state,*other);});
    rejects([&]{appendRccCuts(data,state,{{3,3}},id);});rejects([&]{appendRccCuts(data,state,{{99}},id);});
    rejects([&]{appendRccCuts(data,state,{{}},id);});
    auto bad=*state;bad.definitions[0].rhs++;rejects([&]{validateCutState(bad,*data);});
    bad=*state;bad.definitions[0].customers.push_back(2);rejects([&]{validateCutState(bad,*data);});
}
void numeric() {
    auto r=[](std::vector<double> d,double q){return RCCs::internalRhs(d,q);};
    check(r({4,4},10)==1,"must use Q, not external remaining capacity");
    check(r({4,4},5)==0,"counterexample setup");
    check(r({0,0},1)==2 && r({5,5},10)==1 && r({5,6},10)==0,"ceil boundary");
    check(r({9007199254740991.,1},9007199254740991.)==0,"integer ceil above double-sum exact range");
    rejects([&]{r({1},0);});rejects([&]{r({1},9007199254740992.);});rejects([&]{r({.5},3);});
    rejects([&]{r({4},3);});rejects([&]{r({1},std::numeric_limits<double>::infinity());});
    rejects([&]{r(std::vector<double>(2049,9007199254740991.),9007199254740991.);});
}
void validity() {
    // Exhaust all route partitions/orderings of four clients and every S, including zero demand.
    std::size_t plans=0,checks=0;
    auto s=sample();s.externalStarts.clear();s.customers.push_back({17,{0,0},1,0,90,0});
    const auto sets=allSets(s);
    for(int q=1;q<=4;++q)for(int code=0;code<81;++code) {
        int tmp=code;s.originStart.remainingCapacity=q;for(auto& c:s.customers){c.demand=tmp%3;tmp/=3;}
        if(std::any_of(s.customers.begin(),s.customers.end(),[&](auto c){return c.demand>q;}))continue;
        auto data=std::make_shared<const StageData>(s);Cuts::CutId next=1;auto cuts=appendRccCuts(data,{},sets,next);
        std::vector<int> perm{0,1,2,3};do{for(int breaks=0;breaks<8;++breaks) {
            std::vector<StageRoute> routes(1);double load=0;bool ok=true;
            for(int j=0;j<4;++j) {
                if(j && (breaks&(1<<(j-1)))){load=0;routes.push_back({});}
                load+=s.customers[perm[j]].demand;if(load>q)ok=false;routes.back().customerSequence.push_back(s.customers[perm[j]].id);
            }
            if(!ok)continue;++plans;
            for(std::size_t j=0;j<sets.size();++j) {
                int h=0;for(const auto& r:routes)h+=internal(r,sets[j]);
                check(h<=cuts->definitions[j].rhs,"RCC removed a valid integer partition");++checks;
            }
        }}while(std::next_permutation(perm.begin(),perm.end()));
    }
    std::cout<<"integer_plans="<<plans<<" cut_checks="<<checks<<'\n';
}
}
int main(int argc,char** argv){try{const std::string c=argc>1?argv[1]:"";if(c=="values")values();else if(c=="numeric")numeric();else if(c=="validity")validity();else throw std::runtime_error("unknown case");std::cout<<"PASS "<<c<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
