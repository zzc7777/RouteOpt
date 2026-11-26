// Compile this SAME driver against b9a032e and current separator. No solver/pricing.
// Input is the frozen RC101 diagnostic POOL, not a new production instance format.
#include "lm_src_controller.hpp"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
using namespace RouteOpt;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void sequence(const std::vector<int>& v){std::cout<<'[';for(std::size_t i=0;i<v.size();++i)std::cout<<(i?",":"")<<v[i];std::cout<<']';}
int main(int argc,char** argv){try {
    require(argc==4 || argc==6,"lm_replay frozen-root.log customers maxWork [maxBase memory:on|off]");
    const int n=std::stoi(argv[2]);Cuts::SeparationWork work;work.budget.maxWork=std::stoull(argv[3]);
    work.budget.deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
    std::ifstream file(argv[1],std::ios::binary);require(bool(file),"input not found");
    const std::string bytes((std::istreambuf_iterator<char>(file)),{});std::string text=bytes,line;
    // Historical Windows PowerShell redirects are UTF-16LE; diagnostic fields are ASCII.
    if(bytes.size()>=2 && static_cast<unsigned char>(bytes[0])==255 && static_cast<unsigned char>(bytes[1])==254) {
        require(bytes.size()%2==0,"truncated UTF-16 log");text.clear();
        for(std::size_t j=2;j<bytes.size();j+=2)text.push_back(bytes[j+1]==0?bytes[j]:'?');
    }
    std::istringstream input(text);
    std::vector<std::vector<int>> routes;std::vector<double> weights;bool root=false;
    while(std::getline(input,line)) {
        if(line.starts_with("ROOT ")){require(!root,"multiple root snapshots");root=true;
            require(line.find(" lm=0")!=std::string::npos,"driver requires no prior lm cuts");}
        if(!line.starts_with("POOL "))continue;
        const auto wp=line.find("weight="),cp=line.find("customers=[");
        require(wp!=std::string::npos && cp!=std::string::npos,"malformed frozen pool");
        const auto id=std::stoull(line.substr(8));require(id==routes.size(),"noncontiguous pool");
        weights.push_back(std::stod(line.substr(wp+7)));routes.emplace_back();
        auto data=line.substr(cp+11);for(char& c:data)if(c==','||c==']')c=' ';
        std::istringstream row(data);for(int i;row>>i;){require(i>=1 && i<=n,"customer outside replay domain");routes.back().push_back(i);}
    }
    require(root && !routes.empty(),"missing root/pool");
    std::vector<Cuts::CutColumnView> views;for(std::size_t j=0;j<routes.size();++j)views.push_back({routes[j],weights[j]});
    Cuts::LmSrcSeparationOptions options;
#ifdef RANK1_WEIGHTED_REPLAY
    options.maxBaseSize=argc==6?std::stoi(argv[4]):3;
    options.optimizeMemory=argc==6 && std::string(argv[5])=="on";
#else
    require(argc==4,"frozen replay has only legacy family");
#endif
    auto result=Rank1Cuts::separate(n,views,{},options,work);
    std::cout<<std::setprecision(17)<<"REPLAY status="<<int(result.status)<<" work="<<work.used<<" generated="<<result.statistics.generated
        <<" accepted="<<result.candidates.size()<<" seconds="<<result.statistics.seconds<<" columns="<<routes.size()<<'\n';
    for(const auto& c:result.candidates) {
        // Independent segment-floor coefficient; does not use production advance/coefficient.
        const std::set<int> base(c.definition.customers.begin(),c.definition.customers.end()),memory(c.definition.memory.begin(),c.definition.memory.end());
        std::map<int,int> multiplier;for(std::size_t i=0;i<c.definition.customers.size();++i){
#ifdef RANK1_WEIGHTED_REPLAY
            multiplier[c.definition.customers[i]]=c.definition.multipliers.empty()?1:c.definition.multipliers[i];
#else
            multiplier[c.definition.customers[i]]=1;
#endif
        }
        long double lhs=0;
        for(std::size_t j=0;j<routes.size();++j){int run=0,value=0;
            for(int i:routes[j]){if(!memory.contains(i)){value+=run/c.definition.denominator;run=0;}else run+=multiplier[i];}value+=run/c.definition.denominator;
            lhs+=static_cast<long double>(weights[j])*value;}
        require(double(lhs-c.definition.rhs)==c.violation && c.violation>1e-6,"candidate violates independent audit");
        std::cout<<"CANDIDATE violation="<<c.violation<<" base=";sequence(c.definition.customers);
        std::cout<<" memory=";sequence(c.definition.memory);
        if(argc==6){std::vector<int> weights;for(int j:c.definition.customers)weights.push_back(multiplier[j]);std::cout<<" multipliers=";sequence(weights);std::cout<<" denominator="<<c.definition.denominator;}
        std::cout<<'\n';
    }
    require(work.used<=work.budget.maxWork,"budget overflow");
    std::cout<<"AUDIT candidates="<<result.candidates.size()<<" verified=1\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
