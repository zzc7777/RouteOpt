/* RouteOpt DVRP, GPL-3.0. One matched-quota customer-only batch on a frozen LP. */
#include "lm_src_controller.hpp"
#include "route_opt_macro.hpp"
#include "stage_data.hpp"
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace RouteOpt;
using namespace RouteOpt::Application::DVRP;

int main() try {
    std::cin.exceptions(std::ios::failbit|std::ios::badbit);
    int n,starts,cols,quota;
    std::cin >> n >> starts >> cols >> quota;
    if (n<=8 || n>=MAX_NUM_CUSTOMERS || starts<2 || cols<1 || quota<1 || quota>1998)
        throw std::runtime_error("invalid dimensions for aligned customer control");
    Cuts::LmSrcSeparationOptions o;
    o.perStart=true;
    o.maxCandidates=o.maxActiveCuts=1998;
    o.maxUpdates=quota;
    o.maxMemory=n;
    o.maxArcMemory=std::size_t(n)*(n+1)/2;
    o.maxStatesPerCustomer=127;
    o.routeOptCandidates=true;
    o.balancedSelection=false;
    for (int j=0;j<starts;++j) {
        int key;
        std::cin >> key;
        if (!o.startModes.emplace(key,Cuts::LmMemoryMode::Node).second)
            throw std::runtime_error("duplicate start key");
    }
    std::vector<Location> v(n+2);
    for (int i=1;i<=n+1;++i) std::cin >> v[i].x >> v[i].y;
    std::vector<std::vector<double>> dist(n+2,std::vector<double>(n+2));
    for (int i=1;i<=n;++i)
        for (int j=1;j<=n+1;++j) dist[i][j]=routeOptDistance(v[i],v[j]);
    std::vector<std::vector<int>> routes(cols);
    std::vector<Cuts::CutColumnView> views;
    for (auto& route:routes) {
        int key,size;
        double x;
        std::cin >> key >> x >> size;
        if (size<0 || size>n) throw std::runtime_error("invalid route length");
        route.resize(size);
        for (auto& i:route) std::cin >> i;
        views.push_back({route,x,key});
    }
    // No customer history in a pure mixed root. Existing mixed rows are frozen in the LP.
    Cuts::SeparationWork work;
    work.budget.maxWork=std::numeric_limits<std::size_t>::max()/8;
    const auto batch=Rank1Cuts::separate(n,views,{},o,work,&dist);
    if (batch.status!=Cuts::SeparationStatus::Complete)
        throw std::runtime_error("incomplete customer separation "+batch.message);
    std::cout << std::setprecision(17) << batch.candidates.size() << '\n';
    for (const auto& item:batch.candidates) {
        const auto& c=item.definition;
        if (c.mixed() || c.byStart.size()!=o.startModes.size()) throw std::runtime_error("unexpected rule");
        std::cout << c.denominator << ' ' << c.rhs << ' ' << item.violation << ' ' << c.customers.size();
        for (int i:c.customers) std::cout << ' ' << i;
        for (std::size_t j=0;j<c.customers.size();++j)
            std::cout << ' ' << (c.multipliers.empty()?1:c.multipliers.at(j));
        for (const auto& [key,rule]:c.byStart) {
            if (rule.memoryMode!=Cuts::LmMemoryMode::Node) throw std::runtime_error("expected node memory");
            std::cout << ' ' << key << ' ' << rule.memory.size();
            for (int i:rule.memory) std::cout << ' ' << i;
        }
        std::cout << '\n';
    }
    return 0;
} catch(const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
