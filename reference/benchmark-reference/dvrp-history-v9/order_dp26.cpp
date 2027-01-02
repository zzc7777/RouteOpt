// Standalone training-only pricing harness. No solver or holdout access.
#include "order_dp26.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <random>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace history26;

static void check(bool ok,const char* why){
    if(!ok)throw std::runtime_error(why);
}

static double forward(const Instance& d,const Origin& v,const Sequence& q){
    double time=v.time,cap=v.capacity,val=-v.dual;
    int a=-1;
    for(int i:q){
        const auto& s=d.stop[i];
        const double step=a==-1?v.to[i]:d.leg[a][i];
        time=std::max(time+step,s.ready);
        cap-=s.demand;
        if(time>s.due+eps||cap<-eps)return inf;
        val+=step-s.dual;
        time+=s.service;a=i;
    }
    return time+d.leg[a][0]<=d.deadline+eps?val+d.leg[a][0]:inf;
}

static double enumeration(const Instance& d,const Sequence& order,int minOld,bool insert){
    double best=inf;
    auto compare=[&](const Sequence& q){
        if(q.size()>=2)for(const auto& v:d.origin)best=std::min(best,forward(d,v,q));
    };
    for(int mask=1;mask<1<<order.size();++mask){
        Sequence q;
        for(int j=0;j<int(order.size());++j)if((mask>>j)&1)q.push_back(order[j]);
        if(int(q.size())<minOld)continue;
        compare(q);
        if(insert)for(int j=0;j<=int(q.size());++j){
            q.insert(q.begin()+j,d.event);compare(q);
            q.erase(q.begin()+j);
        }
    }
    return best;
}

static void test(){
    std::mt19937 rng(36026);
    auto draw=[&](unsigned high){return double(rng()%high);};
    Repair search;
    int checked=0,empty=0,inserted=0,otherOrigin=0,partial=0;
    for(int i=0;i<500;++i){
        const int n=2+int(draw(9));
        Instance d;
        d.deadline=60.+draw(100);d.event=1+int(draw(n));
        d.stop.resize(n+1);d.leg.resize(n+1);
        Sequence order;
        for(int j=1;j<=n;++j){
            const double early=draw(120);
            d.stop[j]={draw(7),early,early+draw(80),draw(8),draw(56)-12.};
            // Deliberately nonmetric costs, signed prices and waiting.
            for(int k=0;k<=n;++k)d.leg[j].push_back(draw(220)/10.);
            if(j!=d.event)order.push_back(j);
        }
        std::shuffle(order.begin(),order.end(),rng);
        for(int u=0;u<4;++u){
            Origin o{3*u,draw(55),draw(30),u?draw(30)-20.:0.,{}};
            for(int j=0;j<=n;++j)o.to.push_back(draw(250)/10.);
            d.origin.push_back(o);
        }
        d.bounds();
        for(int minOld:{1,2})for(bool allow:{false,true}){
            const Answer a=search.solve(d,order,minOld,250000,60000,allow);
            const double best=enumeration(d,order,minOld,allow);
            check(!a.cut,"unexpected truncation");
            ++checked;
            if(best==inf){check(a.key==-1&&a.value==inf&&a.seq.empty(),"false witness");++empty;continue;}
            check(std::abs(best-a.value)<1.e-7,"incorrect pricing");
            check(a.key>=0&&a.key%3==0&&std::abs(forward(d,d.origin.at(a.key/3),a.seq)-best)<1.e-7,
                  "wrong key, time or load");
            auto pos=order.begin();int count=0,fresh=0;
            for(int j:a.seq)if(j==d.event)++fresh;
            else{
                pos=std::find(pos,order.end(),j);
                check(pos!=order.end(),"missing order witness");++pos;++count;
            }
            check(count>=minOld&&a.seq.size()>=2&&fresh<=int(allow)&&fresh==a.containsEvent,
                  "order or disclosure lost");
            inserted+=fresh;otherOrigin+=a.key!=0;
        }
        auto locked=order;
        locked.insert(locked.begin()+int(draw(unsigned(n))),d.event);
        const int pick=i%4;
        // Reference ignores the old/new distinction in this control.
        // A length >= 2 always includes at least one old visit.
        Instance only=d;
        only.origin={d.origin.at(pick)};
        const auto exact=enumeration(only,locked,1,false);
        const auto same=search.solve(d,locked,1,250000,60000,false,pick);
        check(!same.cut&&((exact==inf&&same.key==-1)||
            (same.key==d.origin[pick].key&&std::abs(same.value-exact)<1.e-7)),"fixed placement");
        const Answer early=search.solve(d,order,1,1);
        check(early.cut&&early.extensions==1,"budget not enforced");
        ++partial;
        if(i==0){
            for(const Sequence& bad:std::vector<Sequence>{{d.event},{0},{order[0],order[0]},{n+2}}){
                bool rejected=false;
                try{search.solve(d,bad);}catch(const std::invalid_argument&){rejected=true;}
                check(rejected,"accepted invalid order");
            }
        }
    }
    check(empty&&inserted&&otherOrigin&&partial,"incomplete exercise");
    std::cout<<"Enumerated "<<checked<<" families, empty "<<empty<<", with event "<<inserted
             <<", external "<<otherOrigin<<", truncations "<<partial<<'\n';
}

// Text input. The fixed width output has no implicit struct padding.
// Positional masks are for offline inspection only, never for solving.
template<class T> static void write(const T& x){
    std::cout.write(reinterpret_cast<const char*>(&x),sizeof x);
}
static void batch(int minOld,int mode=0){
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    std::ios::sync_with_stdio(false);std::cin.tie(nullptr);
    Repair search;int n;
    while(std::cin>>n){
        Instance d;
        int m,L,T;
        std::cin>>m>>L>>T>>d.event>>d.deadline;
        check(std::cin&&n>=2&&n<=128&&m>=1&&m<=129&&L>=0&&L<50000&&
              T>=1&&T<10000,"bad batch dimensions");
        d.stop.resize(n+1);d.leg.resize(n+1);d.origin.resize(m);
        for(int i=1;i<=n;++i){
            auto& a=d.stop[i];
            std::cin>>a.demand>>a.ready>>a.due>>a.service;
            d.leg[i].resize(n+1);
            for(auto& v:d.leg[i])std::cin>>v;
        }
        for(auto& a:d.origin){
            std::cin>>a.key>>a.time>>a.capacity;
            a.to.resize(n+1);
            for(int i=1;i<=n;++i)std::cin>>a.to[i];
        }
        d.bounds();
        std::vector<Sequence> orders(L);
        std::vector<int> fixed(L,-1);
        for(int j=0;j<L;++j){
            auto& q=orders[j];
            if(mode){
                std::cin>>fixed[j];
                check(fixed[j]>=0&&fixed[j]<m,"invalid control start");
            }
            int len=0;std::cin>>len;
            check(len>=1&&len<=(mode?n:n-1),"bad order length");
            q.resize(len);for(int& v:q)std::cin>>v;
            if(mode==2||mode==4)q.erase(std::remove(q.begin(),q.end(),d.event),q.end());
        }
        for(int t=0;t<T;++t){
            for(int j=1;j<=n;++j)std::cin>>d.stop[j].dual;
            for(auto& a:d.origin)std::cin>>a.dual;
            check(bool(std::cin),"premature EOF");
            for(int h=0;h<L;++h){
                const auto& order=orders[h];
                const Answer z=search.solve(d,order,minOld,250000,60000,
                                             mode==0||mode==2||mode==4,mode>=3?-1:fixed[h]);
                check(!z.cut,"training query truncated");
                std::uint64_t mask[2]={0,0};
                std::int32_t gap=-1;
                int j=0,k=0,skipped=0;
                for(int id:z.seq)if(id==d.event)gap=k;
                else{
                    while(j<int(order.size())&&order[j]!=id){
                        if(order[j]==d.event)++skipped;
                        ++j;
                    }
                    check(j<int(order.size()),"ordering failure");
                    const int bit=j-skipped;
                    mask[bit/64]|=std::uint64_t(1)<<(bit%64);
                    ++j;++k;
                }
                write(z.value);write(std::int32_t(z.key));write(gap);
                write(mask[0]);write(mask[1]);write(std::int32_t(z.extensions));
            }
        }
    }
    check(std::cin.eof()&&std::cout.good(),"I/O failed");
}

int main(int argc,char** argv){
    try{
        if(argc==2&&std::string(argv[1])=="test")test();
        else if(argc==2&&(std::string(argv[1])=="1"||std::string(argv[1])=="2"))
            batch(argv[1][0]-'0');
        else if(argc==2&&std::string(argv[1])=="fixed")batch(1,1);
        else if(argc==2&&std::string(argv[1])=="gap")batch(1,2);
        else if(argc==2&&std::string(argv[1])=="start")batch(1,3);
        else if(argc==2&&std::string(argv[1])=="both")batch(1,4);
        else throw std::runtime_error("use test, 1, 2, fixed, gap, start or both");
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
