// One flexible repair per preceding ordered route, under a current uncut
// cost dual. This is a pricing heuristic. No global bound is returned.
#pragma once
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace history26 {
using Sequence=std::vector<int>;
constexpr double eps=1.e-8;
constexpr double inf=std::numeric_limits<double>::infinity();

struct Customer {
    double demand{},ready{},due{},service{},dual{};
};
struct Origin {
    int key{};
    double time{},capacity{},dual{};
    std::vector<double> to;
};
// Dense indices 1..n. Index zero is only the return depot. Load the
// travel matrix used for feasibility and cost by the actual solver.
struct Instance {
    std::vector<Customer> stop;
    std::vector<Origin> origin;
    std::vector<std::vector<double>> leg;
    int event{};
    double deadline{},maxLoad{},earliest{inf};

    void bounds(){
        maxLoad=0.;earliest=inf;
        for(const auto& v:origin){
            maxLoad=std::max(maxLoad,v.capacity);
            earliest=std::min(earliest,v.time);
        }
    }
};
struct Answer {
    double value=inf;
    int key=-1;
    Sequence seq;
    bool containsEvent{};
    bool cut{};
    int extensions{},stored{};
};

// Two fronts per current position, depending on whether the disclosure
// is in the suffix. A third front holds suffixes starting with that event.
// When scan advances one step to the left, all suffixes already present
// can be skipped to. Waiting is allowed. A later latest service, a smaller
// required load and lower reduced cost are jointly sufficient for extension
// dominance (on the SAME front). No triangle inequality is needed.
class Repair {
    struct Label {
        double last,load,price;
        int first,next,old;
    };
    std::vector<Label> arena;
    Sequence plain,mixed,inserted,atPlain,atMixed;
    std::vector<int> unique;
    int best=-1;
public:
    // Limits bound work, not the optimum. A truncated call still only
    // returns feasible witnesses. Offline diagnostics reject truncation.
    Answer solve(const Instance& d,const Sequence& order,int minOld=1,
                 int maxExtensions=250000,int maxLabels=60000,bool allowEvent=true,
                 int originIndex=-1){
        if(originIndex<-1||originIndex>=int(d.origin.size()))
            throw std::invalid_argument("invalid pricing start");
        if(d.event<=0||d.event>=int(d.stop.size())||d.origin.empty()||
           minOld<1||minOld>2||maxExtensions<1||maxLabels<1)
            throw std::invalid_argument("invalid history pricing domain");
        unique.assign(d.stop.size(),0);
        for(int i:order)
            if(i<=0||i>=int(d.stop.size())||(allowEvent&&i==d.event)||unique[i]++)
                throw std::invalid_argument("non-elementary projection");
        best=-1;
        Answer ans;
        if(int(order.size())<minOld)return ans;
        arena.clear();plain.clear();mixed.clear();inserted.clear();
        arena.push_back({d.deadline,0.,0.,0,-1,0});
        plain.push_back(0);

        auto covers=[minOld](const Label& a,const Label& b){
            // Sufficient condition even if no extra old visit is required.
            // Keep length-one suffixes out of competition with feasible
            // terminals (two or more visits).
            return a.price<=b.price && a.load<=b.load && a.last>=b.last &&
                   a.old>=std::min(minOld,b.old) && (a.next!=0||b.next==0);
        };
        auto prepend=[&](int v,int suffix,Sequence& front){
            if(ans.extensions>=maxExtensions || int(arena.size())-1>=maxLabels){
                ans.cut=true;return;
            }
            ++ans.extensions;
            const auto& c=d.stop[v];
            const auto& z=arena[suffix];
            const double load=c.demand+z.load;
            if(load>d.maxLoad+eps)return;
            const double dist=d.leg[v][z.first];
            const double latest=std::min(c.due,z.last-dist-c.service);
            if(latest+eps<c.ready||latest+eps<d.earliest)return;
            const Label a{latest,load,z.price+dist-c.dual,v,suffix,z.old+int(v!=d.event)};
            for(int id:front)if(covers(arena[id],a))return;
            auto end=std::remove_if(front.begin(),front.end(),
                [&](int id){return covers(a,arena[id]);});
            front.erase(end,front.end());
            const int id=int(arena.size());
            arena.push_back(a);
            front.push_back(id);
            if(suffix==0||a.old<minOld)return;
            const int finish=originIndex<0?int(d.origin.size()):originIndex+1;
            for(int b=originIndex<0?0:originIndex;b<finish;++b){
                const auto& start=d.origin[b];
                const double leg=start.to[v];
                if(start.capacity+eps<a.load||start.time+leg>a.last+eps)continue;
                const double rc=a.price+leg-start.dual;
                if(rc<ans.value){
                    best=id;ans.key=start.key;ans.value=rc;
                }
            }
        };
        auto extend=[&](int v,const Sequence& from,Sequence& front){
            for(int id:from){
                if(ans.cut)break;
                prepend(v,id,front);
            }
        };
        if(allowEvent)prepend(d.event,0,inserted);
        for(auto i=order.rbegin();i!=order.rend()&&!ans.cut;++i){
            atPlain.clear();atMixed.clear();
            extend(*i,plain,atPlain);
            extend(*i,mixed,atMixed);
            extend(*i,inserted,atMixed);
            // Only suffixes WITHOUT an event can follow a new insertion.
            if(allowEvent)extend(d.event,atPlain,inserted);
            plain.insert(plain.end(),atPlain.begin(),atPlain.end());
            mixed.insert(mixed.end(),atMixed.begin(),atMixed.end());
        }
        ans.stored=int(arena.size())-1;
        for(int j=best;j>0;j=arena[j].next){
            ans.seq.push_back(arena[j].first);
            ans.containsEvent|=arena[j].first==d.event;
        }
        return ans;
    }
};
} // namespace history26
