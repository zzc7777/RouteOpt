// Offline feature export. Training records never enter the deployed model.
#include "../market26.hpp"
#include <cstdint>
#include <cstdio>
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using namespace history26;
template<class T> void put(const std::vector<T>& a){
    std::cout.write(reinterpret_cast<const char*>(a.data()),a.size()*sizeof(T));
}
int main(){
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    std::ios::sync_with_stdio(false);std::cin.tie(nullptr);
    static_assert(sizeof(Feature)==sizeof(float)*F && sizeof(PairFeature)==sizeof(float)*E);
    try{
        int n;
        while(std::cin>>n){
            Context a;auto& d=a.d;
            int m{},l{},t{};
            std::cin>>m>>l>>t>>d.event>>d.deadline;
            require26(n>=2&&n<=128&&m>=1&&m<=129&&l>0&&l<=50000&&t==1,"invalid feature input");
            d.stop.resize(n+1);d.leg.resize(n+1);d.origin.resize(m);
            for(int i=1;i<=n;++i){
                auto& z=d.stop[i];std::cin>>z.demand>>z.ready>>z.due>>z.service;
                d.leg[i].resize(n+1);
                for(auto& v:d.leg[i])std::cin>>v;
            }
            for(auto& s:d.origin){
                std::cin>>s.key>>s.time>>s.capacity;
                s.to.resize(n+1);
                for(int j=1;j<=n;++j)std::cin>>s.to[j];
            }
            a.orders.resize(l);
            auto read=[&](Sequence& q){
                int len=-1;std::cin>>len;
                require26(len>=0&&len<n,"order length");q.resize(len);
                std::vector<char> seen(n+1);
                for(int& v:q){
                    std::cin>>v;require26(v>0&&v<=n&&v!=d.event&&!seen[v],"bad old visit");
                    seen[v]=1;
                }
            };
            for(auto& q:a.orders)read(q);
            for(int i=1;i<=n;++i)std::cin>>d.stop[i].dual;
            for(auto& s:d.origin)std::cin>>s.dual;
            for(auto& s:d.origin)std::cin>>s.to[0];
            int p=0;std::cin>>p;require26(p>0&&p<=n+m,"old assignment");
            a.plan.resize(p);
            for(auto& block:a.plan){std::cin>>block.start;read(block.q);}
            require26(bool(std::cin),"missing current data");
            d.bounds();a.validate();
            auto b=a.anchor();
            const auto chosen=a.maximal();
            Graph g(a,b);
            put(std::vector<double>{b.unit,double(chosen.size())});put(b.credit);put(chosen);
            put(g.node);put(g.edge);put(g.mask);
        }
        require26(std::cin.eof()&&std::cout.good(),"input/output failure");
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
