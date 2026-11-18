#include "cut_test_support.hpp"
#include "rcc_controller.hpp"
#include <iostream>
using namespace CutTest;
using namespace RouteOpt;
namespace {
template<class F>void rejects(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}check(rejected,"expected input rejection");}
void values() {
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
