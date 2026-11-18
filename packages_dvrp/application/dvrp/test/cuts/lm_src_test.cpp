// Independent segmented-floor oracle; never calls the production state transition.
#include "lm_src_controller.hpp"
#include <algorithm>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
using namespace RouteOpt;
void check(bool x,const char* why){if(!x)throw std::runtime_error(why);}
int oracle(const Cuts::CutDefinition& c,const std::vector<int>& seq) {
    const std::set<int> base(c.customers.begin(),c.customers.end()),memory(c.memory.begin(),c.memory.end());
    int run=0,total=0;
    for(int i:seq){if(!memory.contains(i)){total+=run/2;run=0;}else run+=base.contains(i);}
    return total+run/2;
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
void separation() {
    std::vector<std::vector<int>> routes{{1,2},{1,3},{2,3}};std::vector<Cuts::CutColumnView> views;
    for(const auto& r:routes)views.push_back({r,.5});Cuts::SeparationWork w;
    auto r=Rank1Cuts::separate(3,views,{}, {},w);
    check(r.status==Cuts::SeparationStatus::Complete && r.candidates.size()==1,"triangle not separated");
    check(r.candidates[0].definition.customers==std::vector<int>({1,2,3}) && r.candidates[0].violation==.5,"triangle coefficient");
    const auto work=r.statistics.work;
    for(std::size_t limit=0;limit<work;++limit){Cuts::SeparationWork limited;limited.budget.maxWork=limit;
        const auto stopped=Rank1Cuts::separate(3,views,{}, {},limited);
        check(stopped.status==Cuts::SeparationStatus::SoftLimit && stopped.candidates.empty(),"partial candidate on cancellation");}
    Cuts::SeparationWork dead;dead.budget.deadline=std::chrono::steady_clock::now();
    check(Rank1Cuts::separate(3,views,{}, {},dead).status==Cuts::SeparationStatus::TimeLimit,"deadline");
    Cuts::LmSrcSeparationOptions cap;cap.maxMemory=2;Cuts::SeparationWork small;
    check(Rank1Cuts::separate(3,views,{},cap,small).candidates.empty(),"memory silently truncated");
    std::cout<<"cancel_prefixes="<<work<<'\n';
}
int main(int argc,char** argv){try{const std::string s=argc>1?argv[1]:"";
    if(s=="values")values();else if(s=="memory")memory();else if(s=="dominance")dominance();else if(s=="separation")separation();else if(s=="validity")validity();else throw std::runtime_error("unknown test");
    std::cout<<"PASS "<<s<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
