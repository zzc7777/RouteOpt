/* RouteOpt DVRP, GPL-3.0. Selective monotone ng augmentation. */
#include "ng_route.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <numeric>
namespace RouteOpt::Application::DVRP {
void validateNgState(const NgState& s,const StageData& data) {
    if(s.data.get()!=&data || !s.revision || s.neighborhoods.size()!=data.n()+1u)
        throw std::invalid_argument("ng stage identity/shape mismatch");
    for(int i=1;i<=data.n();++i) {
        if(!s.neighborhoods[i].test(i) || s.neighborhoods[i].test(0)
            || (s.neighborhoods[i]>>(data.n()+1)).any())
            throw std::invalid_argument("ng neighborhood must contain self and only stage customers");
    }
}
std::shared_ptr<const NgState> makeNgState(std::shared_ptr<const StageData> d,std::size_t size) {
    if(!d || !d->resourcesPrepared || !size || d->n()>=MAX_NUM_CUSTOMERS)
        throw std::invalid_argument("ng requires prepared stage, positive size and bounded bitset");
    auto s=std::make_shared<NgState>();s->data=std::move(d);
    const int n=s->data->n();s->neighborhoods.resize(n+1);
    for(int i=1;i<=n;++i) {
        s->neighborhoods[i].set(i);
        std::vector<int> ids;for(int j=1;j<=n;++j)if(i!=j)ids.push_back(j);
        std::sort(ids.begin(),ids.end(),[&](int a,int b){
            const double da=s->data->distances[i][a],db=s->data->distances[i][b];
            return da<db || (da==db && s->data->stage.customers[a-1].id<s->data->stage.customers[b-1].id);
        });
        for(std::size_t j=0;j<ids.size() && j+1<size;++j)s->neighborhoods[i].set(ids[j]);
    }
    return s;
}
std::vector<DirectedArc> ngBranchRows(const BranchContext& c) {
    if(c.strategy==BranchStrategy::RyanFoster)throw std::invalid_argument("RF + ng is not supported");
    std::vector<DirectedArc> out;
    for(const auto& d:c.decisions) {
        const auto* a=std::get_if<ArcDecision>(&d);
        if(!a)throw std::invalid_argument("ng requires arc decisions");
        if(a->use)out.push_back(a->arc);
    }
    std::sort(out.begin(),out.end());out.erase(std::unique(out.begin(),out.end()),out.end());return out;
}
bool hasRepeatedCustomers(const StageRoute& r) {
    std::set<int> seen;for(int id:r.customerSequence)if(!seen.insert(id).second)return true;return false;
}
bool ngRouteAllowed(const StageRoute& r,const NgState& s,const BranchContext& c) {
    if(c.strategy==BranchStrategy::RyanFoster)throw std::invalid_argument("RF + ng is not supported");
    if(r.customerSequence.size()>static_cast<std::size_t>(s.data->n()))return false;
    routeOptLong memory;
    for(int id:r.customerSequence) {
        const auto it=s.data->index.find(id);if(it==s.data->index.end())return false;
        const int j=it->second;if(memory.test(j))return false;
        memory &= s.neighborhoods.at(j);memory.set(j);
    }
    if(c.decisions.empty())return true;
    const auto arcs=routeBranchArcs(r,c.strategy);
    for(const auto& d:c.decisions) {
        const auto& a=std::get<ArcDecision>(d);
        if(!a.use && std::find(arcs.begin(),arcs.end(),a.arc)!=arcs.end())return false;
    }
    return true; // 1-side is a MASTER equality, never a per-route forced adjacency.
}
std::shared_ptr<const NgState> strengthenNg(const NgState& s,const StageRoute& r,std::size_t cap) {
    const auto& seq=r.customerSequence;
    // Shortest cycle first. Consecutive occurrences suffice; stable ties by position.
    for(std::size_t len=2;len<seq.size();++len)for(std::size_t a=0;a+len<seq.size();++a) {
        if(seq[a]!=seq[a+len])continue;
        const int id=s.data->index.at(seq[a]);bool eligible=true,changed=false;
        for(std::size_t p=a+1;p<a+len;++p) {
            const auto& m=s.neighborhoods.at(s.data->index.at(seq[p]));
            if(!m.test(id)) { changed=true;if(m.count()>=cap)eligible=false; }
        }
        if(!eligible || !changed)continue;
        auto next=std::make_shared<NgState>(s);++next->revision;
        for(std::size_t p=a+1;p<a+len;++p)next->neighborhoods[s.data->index.at(seq[p])].set(id);
        return next;
    }
    return {};
}
std::shared_ptr<const NgState> fullNgState(const NgState& s) {
    auto out=std::make_shared<NgState>(s);++out->revision;
    for(int i=1;i<=s.data->n();++i)for(int j=1;j<=s.data->n();++j)out->neighborhoods[i].set(j);
    return out;
}
}
