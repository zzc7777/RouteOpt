// Beam generation and optional boundary masks. With cover generation, masks
// restrict the following heuristic pricing, never the initial draws.
// Optional ablations: restrict arcs adjacent to the event and/or each
// *individual* vehicle. Origin to customer and return always remain open.
// No mask is returned to a full pricing call.
namespace Gate22 {
thread_local bool active;
thread_local std::map<int,std::vector<unsigned char>> rows;
thread_local size_t nOffer,nStart,nCall,nEvent,nKeep;
void reset(){
    rows.clear();nOffer=nStart=nCall=nEvent=nKeep=0;
}
const unsigned char* source(int key,PricingLevel level){
    if(!active||!key||!root)return nullptr;
    ensure(level==PricingLevel::Light||level==PricingLevel::Heavy,"22 no exact source gate");
    auto it=rows.find(key);
    if(it==rows.end())return nullptr;
    ++nCall;
    return it->second.data();
}
void build(Transport& g){
    if(!active)return;
    const int x=g.x,n=g.n,L=g.L;
    ensure(g.source.at(0)&&x>0&&x<=n&&rows.empty(),"22 bad gate state");
    // Rank real vehicle departures separately from depot departures.
    for(int u=L;u<g.N;++u){
        int key=-g.id.at(u);
        auto& r=rows[key];
        ensure(key>0&&r.empty(),"22 duplicate vehicle key");
        r.assign(L,0);r[0]=r[n+1]=r[x]=1;
        int j=0;
        for(int v:g.outgoing[u])if(v!=x){
            nOffer++;if(j++<width){r[v]=1;++nStart;}
        }
    }
    auto& a=mask.edges;
    std::vector<int> from;
    for(auto& e:g.edges)if(e.v==x&&e.u!=0)from.push_back(e.u);
    std::sort(from.begin(),from.end(),[&](int u,int v){
        auto i=g.scores[u*L+x],j=g.scores[v*L+x];return i==j?u<v:i>j;
    });
    int seen=0;
    for(int u:from){
        const bool keep=seen++<width;
        if(u>=L)rows.at(-g.id.at(u)).at(x)=keep;
        else a.at(L*u+x)=keep;
        nKeep+=keep;++nEvent;
    }
    seen=0;
    for(int v:g.outgoing[x]){
        const bool keep=seen++<width;
        a.at(L*x+v)=keep;nKeep+=keep;++nEvent;
    }
}
bool allow(const Transport& g,int u,int v){
    // The audit also runs after the pricing view has been released. Only
    // immutable IDs in the owned graph may be read there.
    if(!u||u>=g.L)return !active||!u||rows.at(-g.id.at(u))[v];
    return !active||(u!=g.x&&v!=g.x)||mask.edges.at(u*g.L+v);
}
} // Gate22

struct Prefix {
    static constexpr int capacity=14;
    int anchor{},last{},len{};
    std::array<int,capacity> path{};
    double ready{},room{},rc{},penalty{};
    bool inserted{};
};
bool prefixOrder(const Prefix& a,const Prefix& b){
    const auto x=a.rc+a.penalty,y=b.rc+b.penalty;
    if(x!=y)return x<y;
    return std::tie(a.anchor,a.path)<std::tie(b.anchor,b.path);
}
// Retain at most two independent arrival labels per (depth, customer, new-customer flag).
// Every path may close now, or next be extended on the disclosed request, an arc
// chosen by the predictor. No dominance claim is used outside this beam.
void buildRoutes(const StageData& d,const RmpDuals& y,Routes& out){
    auto began=Tick::now();
    auto& g=data; const int n=d.n(),L=n+2,end=n+1;
    ensure(g.n==n&&g.x>0&&g.x<=n&&w.fresh.size()==1,"22 stale graph");
    std::vector<Prefix> beam;
    for(int u=0;u<g.N;++u)if(g.source[u]){
        const auto* a=g.source[u];
        Prefix p;p.last=p.anchor=u;p.ready=a->startTime;p.room=a->remainingCapacity;
        p.rc=a->startKey?-y.externalStarts.at(a->startKey):0.;
        beam.push_back(p);
    }
    struct Option {double cost;Prefix p;};
    std::vector<Option> finals;
    std::vector<double> pi(L);
    for(int v=1;v<=n;++v)pi[v]=y.customers.at(g.id[v]);
    std::vector<std::vector<Prefix>> buckets(2*L);
    double unit=0;
    for(int v=1;v<=n;++v)unit+=d.distances[v][end];
    unit=unit/std::max(n,1)*.10;
    for(int depth=0;!beam.empty()&&depth<std::min(n,Prefix::capacity);++depth){
        for(auto& a:buckets)a.clear();
        for(const auto& p:beam){
            const auto u=p.last; int rank=0;
            const auto& dist=depth?d.distances[u]:d.sourceDistances.at(g.source[u]->startKey);
            for(int v:g.outgoing[u]){
                if(Gate22::active&&!Gate22::allow(g,u,v))continue;
                const bool keep=v==g.x||u==g.x;
                int order=rank;
                if(!keep&&rank++>=width&&depth)continue;
                ++g.expanded;
                if(std::find(p.path.begin(),p.path.begin()+p.len,v)!=p.path.begin()+p.len)continue;
                const auto& c=d.stage.customers[v-1];
                const double arrive=std::max(p.ready+dist[v],c.readyTime);
                if(c.demand>p.room+1.e-6||arrive>c.dueDate+1.e-6||
                   arrive+c.serviceTime+d.distances[v][end]>d.stage.returnDepot.deadline+1.e-6)continue;
                auto a=p;
                a.last=v;a.path[a.len++]=v;a.room-=c.demand;a.ready=arrive+c.serviceTime;
                a.rc+=dist[v]-pi[v];
                a.penalty+=unit*std::log1p(double(order));
                a.inserted=a.inserted||v==g.x;
                auto& bucket=buckets[v+(a.inserted?L:0)];
                if(bucket.size()<2)bucket.push_back(a);
                else{
                    auto& worst=prefixOrder(bucket[0],bucket[1])?bucket[1]:bucket[0];
                    if(prefixOrder(a,worst))worst=a;
                }
            }
        }
        beam.clear();
        for(const auto& a:buckets)for(const auto& p:a){
            beam.push_back(p);
            const auto rc=p.rc+d.distances[p.last][end];
            if(rc<-tol){
                finals.push_back({rc,p});
            }
        }
    }
    std::sort(finals.begin(),finals.end(),[](const Option& a,const Option& b){
        return a.cost==b.cost?prefixOrder(a.p,b.p):a.cost<b.cost;});
    g.generated+=finals.size();
    const int limit=std::min(160,4*n+4);
    std::vector<int> count(L);
    auto put=[&](const Option& a){
        const auto& p=a.p;
        int key=g.source[p.anchor]->startKey;
        StageRoute r{key,{}};
        for(int j=0;j<p.len;++j)r.customerSequence.push_back(g.id[p.path[j]]);
        if(hasRepeatedCustomers(r)||!validTrial(d,r))return;
        if(y.ng?!ngRouteAllowed(r,*y.ng,y.context):!routeAllowed(r,y.context))return;
        auto rc=price(d,r,y);
        ensure(std::abs(rc-a.cost)<1.e-5,"22 accumulated RC");
        if(rc>=-tol)return;
        out.emplace_back(std::move(r));++g.sent;
    };
    for(int pass=0;pass<=1&&int(out.size())<limit;++pass){
        std::fill(count.begin(),count.end(),0);
        for(const auto& a:finals){
            const bool first=++count[a.p.last]<=2;
            if((pass==0)==first)put(a);
            if(int(out.size())>=limit)break;
        }
    }
    g.search+=sec(began);
}
