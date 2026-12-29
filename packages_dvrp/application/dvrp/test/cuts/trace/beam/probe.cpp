/* RouteOpt DVRP, GPL-3.0. Isolated inspection of the actual private Support
 * used by Mixed::discover. Compile this translation unit instead of linking
 * a second copy of mixed_r1c.cpp. The production API is unchanged. */
#include "mixed_r1c.cpp"
#include <iostream>

namespace RouteOpt::Rank1Cuts::Mixed {
void inspect(int n, int vehicles, int count, int cap, int width) {
    if(n<=0 || vehicles<1 || count<1 || cap<1 || width<1)
        throw std::runtime_error("invalid probe dimensions");
    LmSrcSeparationOptions options;
    options.mixedPairsPerStart=cap;
    options.startModes[0]=LmMemoryMode::Node;
    for(int k=0;k<vehicles;++k) {
        int key;
        std::cin>>key;
        if(key<=0 || !options.startModes.emplace(key,LmMemoryMode::Node).second)
            throw std::runtime_error("bad vehicle list");
    }
    std::vector<std::vector<int>> paths(count);
    std::vector<CutColumnView> columns;
    for(auto& path:paths) {
        int key,length;
        double x;
        std::cin>>key>>x>>length;
        if(length<0 || !options.startModes.contains(key) || !std::isfinite(x) || x==0)
            throw std::runtime_error("bad route");
        path.resize(length);
        for(int& i:path) {
            std::cin>>i;
            if(i<1 || i>n)throw std::runtime_error("bad customer");
        }
        columns.push_back({path,x,key});
    }
    SeparationWork work;
    work.budget.maxWork=std::numeric_limits<std::size_t>::max()/8;
    Support data(n,columns,options,work);
    auto emit=[](char kind,const auto& layer) {
        for(const auto& base:layer) {
            std::cout<<kind;
            for(int i:base)std::cout<<' '<<i;
            std::cout<<'\n';
        }
    };
    for(auto [i,j]:data.seeds)std::cout<<"S "<<i<<' '<<j<<'\n';
    // An intermediate layer has no final-layer connectivity priority.
    // Requiring more external starts than exist makes priority false for
    // every triple and preserves the production score and ordering exactly.
    const auto middle=data.expand(n,3,vehicles+1,width);
    for(const auto& c:middle)if(data.priority(c,vehicles+1))
        throw std::runtime_error("intermediate priority changed");
    emit('I',middle);
    if(vehicles>=2)emit('T',data.expand(n,3,2,width));
    emit('F',data.expand(n,4,1,width));
    std::cout<<"END\n";
}
}

int main(int argc,char**) try {
    if(argc!=1)throw std::runtime_error("unexpected probe argument");
    std::cin.exceptions(std::ios::failbit|std::ios::badbit);
    int num;
    std::cin>>num;
    for(int i=0;i<num;++i) {
        int n,vehicles,count,cap,width;
        std::cin>>n>>vehicles>>count>>cap>>width;
        RouteOpt::Rank1Cuts::Mixed::inspect(n,vehicles,count,cap,width);
    }
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
