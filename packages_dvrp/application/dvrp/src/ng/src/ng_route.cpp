/* RouteOpt DVRP, GPL-3.0. Selective monotone ng augmentation. */
#include "ng_route.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <numeric>
#include <cmath>
#include <limits>
#include <map>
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
std::shared_ptr<const NgState> restoreNgState(const NgState& current,const NgState& saved) {
    if(!current.data || current.data!=saved.data || current.revision==std::numeric_limits<std::size_t>::max())
        throw std::invalid_argument("ng rollback identity/revision mismatch");
    validateNgState(current,*current.data);validateNgState(saved,*current.data);
    auto next=std::make_shared<NgState>(saved);next->revision=current.revision+1;return next;
}
std::shared_ptr<const NgState> reduceNgBySupport(const NgState& s,
    const std::vector<StageRoute>& routes,const std::vector<double>& weights) {
    if(!s.data)throw std::invalid_argument("ng support requires stage data");
    validateNgState(s,*s.data);
    if(routes.size()!=weights.size())throw std::invalid_argument("ng support shape mismatch");
    std::vector<routeOptLong> support(s.neighborhoods.size());
    for(std::size_t r=0;r<routes.size();++r) {
        if(!std::isfinite(weights[r]) || weights[r]<-TOLERANCE)throw std::invalid_argument("ng support weight invalid");
        if(weights[r]<=0)continue;
        const auto& seq=routes[r].customerSequence;
        for(std::size_t p=1;p<seq.size();++p) {
            const auto a=s.data->index.at(seq[p-1]),b=s.data->index.at(seq[p]);
            support[a].set(b);support[b].set(a);
        }
    }
    auto next=std::make_shared<NgState>(s);bool changed=false;
    for(int i=1;i<=s.data->n();++i) {
        support[i].set(i);next->neighborhoods[i]&=support[i];
        changed|=next->neighborhoods[i]!=s.neighborhoods[i];
    }
    if(!changed)return {};
    if(s.revision==std::numeric_limits<std::size_t>::max())throw std::overflow_error("ng revision overflow");
    ++next->revision;return next;
}
std::shared_ptr<const NgState> strengthenNgSupport(const NgState& s,
    const std::vector<StageRoute>& routes,std::size_t cap,std::size_t maxLength) {
    if(!s.data)throw std::invalid_argument("ng support requires stage data");
    validateNgState(s,*s.data);
    if(!cap)throw std::invalid_argument("ng support cap must be positive");
    // RouteOpt scans high-weight support routes, sorts cycles by length, and
    // always considers the shortest class even when it exceeds the soft length.
    struct Cycle {int repeated;std::vector<int> middle;};
    std::vector<Cycle> cycles;
    for(const auto& r:routes) {
        std::map<int,std::size_t> last;
        for(std::size_t p=0;p<r.customerSequence.size();++p) {
            const int j=s.data->index.at(r.customerSequence[p]);
            if(auto old=last.find(j);old!=last.end()) {
                Cycle cycle{j,{}};
                for(auto q=old->second+1;q<p;++q)cycle.middle.push_back(s.data->index.at(r.customerSequence[q]));
                if(!cycle.middle.empty())cycles.push_back(std::move(cycle));
            }
            last[j]=p;
        }
    }
    if(cycles.empty())return {};
    std::stable_sort(cycles.begin(),cycles.end(),[](const auto& a,const auto& b){return a.middle.size()<b.middle.size();});
    auto next=std::make_shared<NgState>(s);bool changed=false;
    const auto shortest=cycles.front().middle.size();
    for(const auto& cycle:cycles) {
        if(cycle.middle.size()>shortest && cycle.middle.size()>maxLength)break;
        bool eligible=true,added=false;
        for(int j:cycle.middle)if(!next->neighborhoods[j].test(cycle.repeated)) {
            added=true;if(next->neighborhoods[j].count()>=cap)eligible=false;
        }
        if(!eligible || !added)continue;
        for(int j:cycle.middle)next->neighborhoods[j].set(cycle.repeated);
        changed=true;
    }
    if(!changed)return {};
    if(s.revision==std::numeric_limits<std::size_t>::max())throw std::overflow_error("ng revision overflow");
    ++next->revision;return next;
}
}
