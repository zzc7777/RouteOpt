// Directed arc graph for transferring a priced LP support to the next stage.
// Row u represents departure, column v represents arrival. The sink is distinct.
namespace Arc22 {
struct Evidence { double pool{},tight{},mass{},plan{},regret=1e7; };
struct Edge {
    int u{},v{};
    double value{};
};
struct Transport {
    int n{},L{},N{},x{},graphs{},calls{};
    std::vector<int> id;
    std::vector<const StartSpec*> source;
    std::vector<std::vector<int>> outgoing;
    std::vector<double> scores;
    std::vector<Edge> edges;
    std::vector<std::vector<float>> features;
    std::vector<std::vector<int>> incidence;
    size_t generated{},sent{},expanded{};
    double infer{},encode{},search{};
};
thread_local Transport data;
thread_local std::string mode,model;
thread_local bool noHistory;
constexpr int width=3;

#include "controls.inc"
#include "cover.inc"

void init(){
    mode=option("HP_LINK22");
    if(mode.empty())return;
    const auto sample=option("HP_SAMPLE22");
    const auto gate=option("HP_GATE22");
    ensure((w.replay||option("HP_DAY20")=="1")&&w.fresh.empty()&&
           option("HP_TEACH").empty()&&w.configured=="cut"&&
           !Rebuild18::enabled()&&Early9::policy=="legacy18","research solver only");
    ensure((mode=="net"||mode=="rule")&&option("HP_DECODE22")=="generate"&&
           option("HP_WIDTH22","3")=="3"&&(sample.empty()||sample=="once")&&
           (gate.empty()||gate=="all"),"invalid generator");
    noHistory=option("HP_NOOLD22")=="1";
    model=option("HP_MODEL22");
    if(mode=="net"){
        const auto& net=Net18::load(model);
        ensure(net.dim==42&&net.scale.size()>=42,"wrong graph model");
        const bool masked=std::all_of(net.scale.begin(),net.scale.begin()+12,[](float v){return v==0.f;});
        ensure(noHistory==masked,"mismatched history control");
    }else ensure(model.empty(),"rule control has no model");
    Gate22::active=gate=="all";
    Sampling22::enabled=sample=="once";
    Sampling22::seed=unsigned(std::stoul(option("HP_DRAWSEED22","1222")));
}
void reset(){
    data=Transport{};
    Gate22::reset();
    Sampling22::st={};
}
void graph(const StageData& d,const RmpDuals& y){
    auto clock=Tick::now();
    ensure(mask.edges.empty()&&w.fresh.size()==1&&!w.ready,"22 unexpected pass");
    auto& g=data;const auto& s=d.stage;++g.graphs;
    const int n=g.n=d.n(),L=g.L=n+2,N=g.N=L+int(s.externalStarts.size());
    const int x=g.x=d.index.at(*w.fresh.begin()),end=n+1;
    g.id.assign(N,0);g.source.assign(N,nullptr);
    g.source[0]=&s.originStart;
    for(int i=1;i<=n;++i)g.id[i]=s.customers[i-1].id;
    std::map<int,int> atLocation,byKey;
    for(int i=L;i<N;++i){
        const auto& a=s.externalStarts[i-L];
        g.id[i]=-a.startKey;g.source[i]=&a;byKey[a.startKey]=i;
        if(a.locationCustomerId)atLocation[a.locationCustomerId]=i;
    }
    const double t=s.currentTime,H=std::max(1.,s.returnDepot.deadline-t),Q=std::max(1.,s.originStart.remainingCapacity);
    const auto& dx=d.distances;
    std::vector<Evidence> hist(N*L);
    std::vector<double> old(N),price(N),early(N,t),late(N,t+H),dur(N),load(N),home(N),sumOut(N),sumIn(N);
    auto arc=[&](int u,int v){return g.source[u]?d.sourceDistances.at(g.source[u]->startKey)[v]:dx[u][v];};
    for(int i=0;i<N;++i){
        if(i==end)continue;
        home[i]=arc(i,end);
        if(g.source[i]){
            int k=g.source[i]->startKey;
            early[i]=late[i]=g.source[i]->startTime;
            load[i]=Q-g.source[i]->remainingCapacity;
            if(k)price[i]=y.externalStarts.at(k);
        }else{
            const auto& c=s.customers[i-1];
            if(!noHistory){
                const auto v=w.past.dual.find(c.id);
                if(v!=w.past.dual.end())old[i]=v->second;
            }
            early[i]=std::max(t,c.readyTime);late[i]=c.dueDate;
            load[i]=c.demand;dur[i]=c.serviceTime;
            price[i]=y.customers.at(c.id);
        }
    }
    auto remember=[&](const StageRoute& r,bool chosen,double rc,double wt){
        int prev=r.startKey?(byKey.contains(r.startKey)?byKey[r.startKey]:-1):0;
        bool active=false;
        auto feed=[&](int i,int j){
            if(i<0||i==j)return;
            auto& e=hist[L*i+j];
            if(chosen)e.plan=1;
            else {++e.pool;e.tight+=rc<1e-5;e.mass+=wt;e.regret=std::min(rc,e.regret);++sumOut[i];++sumIn[j];}
        };
        for(int k:r.customerSequence){
            auto q=d.index.find(k);
            if(q==d.index.end()){
                if(!active&&atLocation.contains(k))prev=atLocation[k];
                continue;
            }
            int j=q->second;
            if(j==x)continue;
            feed(prev,j);prev=j;active=true;
        }
        if(active)feed(prev,end);
    };
    if(!noHistory)for(const auto& r:w.past.plan)remember(r,true,0.,0.);
    if(!noHistory)for(size_t i=0;i<w.past.pool.size();++i)remember(w.past.pool[i],false,w.past.rc[i],w.past.weight[i]);
    g.scores.assign(N*L,-1.e12);g.outgoing.resize(N);
    for(int u=0;u<N;++u)if(u!=end){
        const bool src=g.source[u]!=nullptr;
        for(int v=1;v<=end;++v){
            if(u==v||(src&&v==end))continue;
            const auto dist=arc(u,v);
            const auto eta=early[u]+dur[u]+dist;
            if(eta>late[v]+1.e-6||load[u]+load[v]>Q+1.e-6)continue;
            const auto& h=hist[u*L+v];
            const auto detour=(u==x||v==x)?0.:arc(u,x)+dx[x][v]-dist;
            const auto saving=home[u]+home[v]-dist;
            const double rule=1.e6*(h.mass>1.e-6)+1.e3*std::log1p(h.tight)+10.*std::log1p(h.pool)-dist;
            g.edges.push_back({u,v,rule});
            if(mode=="rule")continue;
            g.incidence.push_back({u+1,-v});
            auto& z=g.features.emplace_back();z.reserve(42);
            auto add=[&](double v){z.push_back(float(v));};
            // Historical variables are adjacent to make the ablation explicit.
            add(h.plan);add(std::log1p(h.pool));add(std::log1p(h.tight));add(h.mass);
            add(h.pool/std::max(1.,sumOut[u]));add(h.pool/std::max(1.,sumIn[v]));
            add(h.pool?std::clamp(h.regret,-50.,100.):100.);
            add(old[u]);add(old[v]);add(old[u]+old[v]-dist);
            add(price[u]-old[u]);add(price[v]-old[v]);
            add(src);add(u==0);add(v==end);add(u==x);add(v==x);
            add(dist);add(saving);add(dist/std::max(1.,home[u]+home[v]));add(home[u]);add(home[v]);
            add(load[u]/Q);add(load[v]/Q);add((load[u]+load[v])/Q);
            add((early[u]-t)/H);add((late[u]-t)/H);add((early[v]-t)/H);add((late[v]-t)/H);
            add(std::max(0.,early[v]-eta)/H);add((late[v]-eta)/H);add((late[u]+dur[u]+dist-late[v])/H);
            add(price[u]);add(price[v]);add(price[u]+price[v]-dist);
            add(detour);add(u==x?0.:arc(u,x));add(v==x?0.:dx[x][v]);add(load[x]/Q);
            add((late[x]-t)/H);add(n);add(N-L);
            if(noHistory)std::fill(z.begin(),z.begin()+12,0.f);
        }
    }
    g.encode=sec(clock);
    if(mode=="net"){
        clock=Tick::now();
        const auto pred=Net18::score(Net18::load(model),g.features,g.incidence);
        ensure(pred.size()==g.edges.size(),"graph output size");
        for(size_t j=0;j<pred.size();++j){
            ensure(std::isfinite(pred[j]),"graph output not finite");
            g.edges[j].value=pred[j];
        }
        ++g.calls;g.infer=sec(clock);Rebuild18::mem.neural=g.infer;
    }
    // The shared LIGHT/HEAVY view has no authority over an exact query.
    mask.reset();mask.stage=s.stageId;mask.n=n;mask.heavy=true;mask.edges.assign(L*L,1);
    for(const auto& e:g.edges){
        g.scores[L*e.u+e.v]=e.value;
        if(e.v!=end)g.outgoing[e.u].push_back(e.v);
    }
    for(int u=0;u<N;++u)if(u!=end){
        auto& a=g.outgoing[u];
        std::sort(a.begin(),a.end(),[&](int v,int w){
            double l=g.scores[u*L+v],r=g.scores[u*L+w];return l==r?v<w:l>r;
        });
        if(g.source[u]||u==x)continue;
        for(int j=1;j<=n;++j)if(j!=u&&j!=x)mask.edges[u*L+j]=0;
        int count=0;
        for(int j:a)if(j!=x){
            ++w.z.sensitive;
            if(count++<width){mask.edges[u*L+j]=1;++w.z.active;}
        }
    }
    Gate22::build(g);
}

void supply(const StageData& d,const DVRP_RmpController& rmp,const RmpLpResult& lp,
            Routes& out,bool& direct){
    if(mode.empty()||!data.n){nextBatch(d,rmp,lp,out,direct);return;}
    const int passes=Sampling22::enabled?1:3;
    if(w.part>=passes){w.z.done=true;return;}
    ++w.part;
    if(Sampling22::enabled)Sampling22::build(d,*lp.duals,out);
    else buildRoutes(d,*lp.duals,out);
    if(out.empty())w.z.done=true;
}
} // Arc22
