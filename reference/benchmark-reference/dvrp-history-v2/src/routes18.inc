// Includes in MemoryExperiment; experimental root pricing only.
#include "net18.inc"
namespace Rebuild18 {
struct Exported {};
struct Action {
    int startIndex{},position{};
    Seq sequence;
    double baseRC{},rank{},support{},fee{},gain{};
    bool taken{};
};
struct Memory {
    std::vector<Action> choices;
    Routes families;
    std::set<Key> sent;
    std::vector<std::vector<int>> rows;
    std::vector<std::vector<float>> X;
    std::vector<int> starts;
    int candidates{},rounds{},submitted{},withFresh{},rejected{},exported{},gen{};
    double neural{},generate{},selection{};
};
thread_local Memory mem;
thread_local std::string mode,domain,modelName;
thread_local int budget,batchLimit,draw,neighborhood;
thread_local double novelty;
thread_local bool detailed,repair,releaseAfterRootLP,deferred;
void unmask(){
    if(!mode.empty()&&releaseAfterRootLP&&neighborhood)mask.reset();
}
bool enabled(){ return !mode.empty(); }
void init(){
    mode=option("HP_MODE18");
    if(!enabled())return;
    ensure(Early9::policy=="legacy18"&&choice.base=="cut","18 isolation");
    ensure(mode=="net"||mode=="rank"||mode=="cover"||mode=="teacher"||mode=="export","18 unknown selector");
    if(mode=="teacher"||mode=="export")ensure(w.replay,"18 offline only");
    modelName=option("HP_MODEL18");
    if(mode=="net")Net18::load(modelName);
    domain=option("HP_DOMAIN18","all");
    ensure(domain=="all"||domain=="plan"||domain=="tight","18 data source");
    budget=std::stoi(option("HP_K18","40"));
    batchLimit=std::stoi(option("HP_PASSES18","1"));
    draw=std::stoi(option("HP_ANCHOR18","0"));
    neighborhood=std::stoi(option("HP_GRAPH18","0"));
    novelty=std::stod(option("HP_NOVEL18","1.5"));
    detailed=option("HP_DETAIL18")=="1";
    repair=option("HP_REPAIR18")=="1";
    releaseAfterRootLP=option("HP_RELEASE18")=="1";
    deferred=option("HP_LAZY18")=="1";
    ensure(!repair||batchLimit>1,"18 repair needs reoptimization");
    ensure(budget>0&&budget<=500&&batchLimit>0&&batchLimit<=10&&draw>=0&&draw<=10&&neighborhood>=0&&neighborhood<=12,"18 range");
}
void reset(){mem=Memory{};}
struct Basis {
    int count{},tight{},plan{},lost{};
    double maxLP{},reduced{1e6};
    std::vector<int> anchor;
};
struct Feasible {
    int a;
    double travel,slack,waiting,finish,room,rc;
};
void construct(const StageData& d,const RmpDuals& y){
    auto t0=Tick::now();
    const auto& s=d.stage; const int n=d.n(); auto& h=w.past;
    const int nid=*w.fresh.begin(),fresh=d.index.at(nid);
    std::vector<const StartSpec*> starts{&s.originStart};
    for(auto& a:s.externalStarts)starts.push_back(&a);
    std::vector<const std::vector<double>*> first;
    std::vector<double> ext,priceNow(n+2),priceOld(n+2),due(n+2),open(n+2),service(n+2),demand(n+2);
    for(auto *a:starts){
        first.push_back(&d.sourceDistances.at(a->startKey));mem.starts.push_back(a->startKey);
        ext.push_back(a->startKey?y.externalStarts.at(a->startKey):0.);
    }
    for(int j=1;j<=n;++j){
        const auto& c=s.customers[j-1]; auto g=h.dual.find(c.id);
        priceNow[j]=y.customers.at(c.id);priceOld[j]=g==h.dual.end()?0.:g->second;
        due[j]=c.dueDate;open[j]=c.readyTime;service[j]=c.serviceTime;demand[j]=c.demand;
    }
    std::map<Seq,Basis> pool;
    auto keep=[&](const StageRoute& r,bool plan,double pr,double lp){
        Seq q; q.reserve(r.customerSequence.size());
        for(auto id:r.customerSequence){
            auto it=d.index.find(id);
            if(it!=d.index.end()&&it->second!=fresh&&std::find(q.begin(),q.end(),it->second)==q.end())q.push_back(it->second);
        }
        if(q.empty())return;
        auto& b=pool[q];
        b.count++;b.plan+=plan;b.tight+=(!plan&&pr<tol);b.lost+=int(r.customerSequence.size()-q.size());
        b.anchor.push_back(r.startKey);
        if(!plan){b.maxLP=std::max(lp,b.maxLP);b.reduced=std::min(b.reduced,pr);}
    };
    for(auto& r:h.plan)keep(r,true,0.,0.);
    if(domain!="plan")for(size_t j=0;j<h.pool.size();++j){
        if(domain=="tight"&&h.rc.at(j)>=tol&&h.weight.at(j)<=1e-6)continue;
        keep(h.pool[j],false,h.rc.at(j),h.weight.at(j));
    }
    const double horizon=std::max(s.returnDepot.deadline,1.);
    const double Q=std::max(1.,s.originStart.remainingCapacity);
    const auto& dx=d.distances;
    std::vector<Feasible> feas;feas.reserve(starts.size());
    std::vector<double> latest(n+2);
    std::vector<int> tmpIds(n+2);
    std::vector<int> freq((n+2)*(n+2));
    for(const auto& [q,b]:pool)for(size_t j=1;j<q.size();++j)freq[q[j-1]*(n+2)+q[j]]+=b.count;
    // A choice denotes (old sequence, current start, gap or no insertion).
    // Backward latest start screening is valid before trying any of the current anchors.
    for(const auto& [base,b]:pool){
        int len=int(base.size());
        double affinity=0,minFreq=1.e6,oldBenefit=0,body=0,oldDemand=0;
        for(int i=0;i<len;++i){
            int j=base[i];oldBenefit+=priceOld[j];oldDemand+=demand[j];
            if(i){double f=freq[base[i-1]*(n+2)+j];affinity+=std::log1p(f);minFreq=std::min(minFreq,f);}
            body+=dx[j][i+1<len?base[i+1]:n+1];
        }
        if(oldDemand>Q+1e-6)continue;
        for(int pos=-1;pos<=len;++pos){
            const bool inserted=pos>=0;
            const double load=oldDemand+(inserted?demand[fresh]:0.);
            if(load>Q+1e-6)continue;
            const int size=len+int(inserted);
            for(int j=0;j<size;++j)tmpIds[j]=(j==pos)?fresh:base[j-(inserted&&j>pos)];
            double deadline=horizon,path=0.,rawDual=0.,maxarc=0.,windows=0.,serviceSum=0.;int to=n+1;
            bool ok=true;
            for(int i=size-1;i>=0;--i){
                int id=tmpIds[i];double arc=dx[id][to];
                deadline=std::min(due[id],deadline-service[id]-arc);
                if(deadline<std::max(open[id],s.currentTime)-1.e-6){ok=false;break;}
                path+=arc;maxarc=std::max(arc,maxarc);rawDual+=priceNow[id];
                windows+=due[id]-std::max(s.currentTime,open[id]);serviceSum+=service[id];
                latest[i]=deadline;to=id;
            }
            if(!ok)continue;
            feas.clear();double best=1.e9;
            for(int a=0;a<int(starts.size());++a){
                auto k=starts[a]; double side=(*first[a])[to];
                ++w.z.attempted;
                if(k->remainingCapacity<load-1.e-6||k->startTime+side>deadline+1.e-6)continue;
                double cost=path+side,rc=cost-rawDual-ext[a];
                ++w.z.valid;
                if(rc>=-tol)continue;
                double clock=k->startTime+side,slack=1.e9,wait=0.;
                for(int j=0;j<size;++j){
                    int id=tmpIds[j]; double at=std::max(clock,open[id]);
                    slack=std::min(slack,due[id]-at);wait+=at-clock;
                    clock=at+service[id]+dx[id][j+1<size?tmpIds[j+1]:n+1];
                }
                if(slack< -1.e-6||clock>horizon+1.e-6)continue;
                best=std::min(best,cost);
                feas.push_back({a,cost,slack,wait,clock,k->remainingCapacity-load,rc});
            }
            if(feas.empty())continue;
            if(draw&&int(feas.size())>draw){
                std::partial_sort(feas.begin(),feas.begin()+draw,feas.end(),[](const Feasible& a,const Feasible& b){
                    return std::tie(a.rc,a.a)<std::tie(b.rc,b.a);
                });
                feas.resize(draw);
            }
            for(auto& v:feas){
                int a=v.a,key=starts[a]->startKey;
                const double side=(*first[a])[to],baseCost=(*first[a])[base[0]]+body;
                const double incremental=v.travel-baseCost;
                bool same=std::find(b.anchor.begin(),b.anchor.end(),key)!=b.anchor.end();
                Action act;
                act.startIndex=a;act.position=pos;act.baseRC=v.rc;act.fee=v.travel;act.support=(b.plan?3.:(b.maxLP>1e-6?2.:(b.tight?1.:0.)))+0.2*same;
                Seq rows;rows.reserve(size+1);
                if(key)rows.push_back(-key);
                for(int i=0;i<size;++i)rows.push_back(s.customers[tmpIds[i]-1].id);
                act.sequence.assign(rows.begin()+(key?1:0),rows.end());
                std::vector<float> x;x.reserve(43);
                auto add=[&](double z){x.push_back(float(z));};
                add(bool(b.plan));add(std::log1p(b.count));add(std::log1p(b.tight));add(b.maxLP);add(b.lost/double(b.count));
                add(same);add(b.reduced>1.e5?0.:std::clamp(b.reduced,-20.,100.));add(affinity/std::max(1,len-1));
                add(len>1?std::log1p(minFreq):0.);add(key!=0);add(len);add(inserted);add(inserted?double(pos)/len:0.);
                add(incremental);add(side);add(v.travel);add(v.travel/size);add(maxarc);add(v.travel-best);
                add((v.travel-best)/std::max(1.,v.travel));add(load/Q);add(v.room/Q);add(v.waiting/horizon);add(v.slack/horizon);
                add((deadline-starts[a]->startTime-side)/horizon);add((horizon-v.finish)/horizon);add(windows/(horizon*size));
                add(s.currentTime/horizon);add((starts[a]->startTime-s.currentTime)/horizon);add(n);add(starts.size());
                add(v.rc);add(v.rc/size);add(ext[a]);add(oldBenefit-baseCost);add((oldBenefit-baseCost)/len);
                add(rawDual-oldBenefit-(inserted?priceNow[fresh]:0.));add(serviceSum/horizon);
                add(demand[fresh]/Q);add((due[fresh]-s.currentTime)/horizon);add(priceNow[fresh]);
                mem.choices.push_back(std::move(act));mem.rows.push_back(std::move(rows));mem.X.push_back(std::move(x));
                if(inserted)++w.z.generatedD;else ++w.z.generatedH;
            }
        }
    }
    mem.candidates=int(mem.choices.size());mem.gen=int(pool.size());
    mem.generate=sec(t0);
}
void learn(const StageData& d){
    if(mode=="export"||detailed){
        std::ofstream f("features.txt");f.exceptions(std::ios::badbit|std::ios::failbit);f<<std::setprecision(9);
        for(int j=0;j<mem.candidates;++j){
            f<<mem.rows[j].size();for(int id:mem.rows[j])f<<' '<<id;
            for(float x:mem.X[j])f<<' '<<x;
            f<<'\n';
        }
    }
    if(mode=="export")throw Exported{};
    if(mode=="teacher"){
        // Training-only hindsight diagnostic, never allowed by full18.
        std::ifstream f(option("HP_TARGET18"));int it,n;double obj;
        ensure(bool(f>>it>>obj>>n),"18 missing train teacher");
        std::string line;std::getline(f,line);std::map<Key,double> y;
        while(std::getline(f,line)){
            double val;int key,id;Seq q;std::istringstream s(line);
            if(!(s>>val>>key))continue;
            while(s>>id)q.push_back(id);
            if(!q.empty())y.emplace(Key{key,q},val);
        }
        for(auto& a:mem.choices)a.rank=y[{mem.starts[a.startIndex],a.sequence}];
    }else if(mode=="net"){
        auto t=Tick::now();
        auto logits=Net18::score(Net18::load(modelName),mem.X,mem.rows);
        mem.neural=sec(t);
        for(size_t i=0;i<logits.size();++i)mem.choices[i].rank=logits[i];
        if(detailed){
            std::ofstream o("logits.txt");o<<std::setprecision(10);
            for(auto x:logits)o<<x<<'\n';
        }
    }else for(auto& a:mem.choices)a.rank=a.support;
}
double value(const Action& a,double rc){
    if(mode=="cover")return std::log(-rc);
    return a.rank+(mode=="rank"?.4*std::log(-rc):0.);
}
// A route is evidence for all its old-to-old arcs. Ignore additional copies
// with the same arc and weaker evidence, e.g. feasibility at many anchors.
// No learned constraint enters the RMP, the branch tree or exact pricing.
void induce(const StageData& d){
    ensure(!choice.net&&mask.edges.empty()&&w.fresh.size()==1,"18 ambiguous graph");
    if(mem.choices.empty())return;
    const int n=d.n(),L=n+2,newId=*w.fresh.begin(),x=d.index.at(newId);
    mask.stage=d.stage.stageId;mask.n=n;mask.heavy=true;
    mask.edges.assign(L*L,1);
    std::vector<double> best(L*L,-1.e99);
    for(const auto& a:mem.choices){
        const auto v=value(a,a.baseRC);
        int prev=0;
        for(int id:a.sequence){
            int next=d.index.at(id);
            if(prev&&prev!=x&&next!=x){
                auto& got=best[L*prev+next];
                got=std::max(got,v);
            }
            prev=next;
        }
    }
    std::vector<std::pair<double,int>> q;
    for(int i=1;i<=n;++i)if(i!=x){
        q.clear();
        for(int j=1;j<=n;++j)if(j!=x&&j!=i&&passes(d,i,j)){
            ++w.z.sensitive;
            if(best[L*i+j]>-1.e98)q.emplace_back(-best[L*i+j],j);
        }
        // If memory never covered this source, retain its full feasible row.
        if(!q.empty()){
            for(int j=1;j<=n;++j)if(j!=x&&j!=i)mask.edges[L*i+j]=0;
            std::sort(q.begin(),q.end());
            for(int k=0;k<std::min(neighborhood,int(q.size()));++k)mask.edges[L*i+q[k].second]=1;
        }
        for(int j=1;j<=n;++j)if(i!=j&&j!=x&&mask.edges[L*i+j]&&passes(d,i,j))++w.z.active;
    }
}
void choose(const StageData& d,const RmpDuals& y,Routes& send){
    auto st=Tick::now();
    std::vector<double> util(mem.candidates);
    std::vector<int> ids;
    for(int i=0;i<mem.candidates;++i){
        auto& a=mem.choices[i];
        if(a.taken||(mode=="teacher"&&a.rank<=0))continue;
        double dual=0;
        for(int k:mem.rows[i])dual+=k<0?y.externalStarts.at(-k):y.customers.at(k);
        double rc=a.fee-dual;
        if(rc>=-tol)continue;
        a.gain=-rc;
        util[i]=value(a,rc);
        ids.push_back(i);
    }
    // Lazy greedy decoding. As a row is represented its marginal weight decreases.
    using Entry=std::pair<double,int>;std::vector<Entry> heap;heap.reserve(ids.size());
    int largest=0;
    for(auto i:ids){
        heap.emplace_back(util[i],-i);
        for(int j:mem.rows[i])largest=std::max(largest,std::abs(j));
    }
    std::vector<int> freq(2*largest+1);
    std::make_heap(heap.begin(),heap.end());
    const double wt=mode=="teacher"?0.:(mode=="cover"?1.:novelty);
    while(!heap.empty()&&int(send.size())<budget){
        std::pop_heap(heap.begin(),heap.end());const auto [previous,neg]=heap.back();heap.pop_back();
        const int i=-neg;
        double add=0.;for(int j:mem.rows[i])add+=1./(1.+freq[largest+j]);
        double now=util[i]+wt*std::log(add/mem.rows[i].size());
        if(!heap.empty()&&Entry{now,neg}<heap.front()){
            heap.emplace_back(now,neg);std::push_heap(heap.begin(),heap.end());continue;
        }
        auto& a=mem.choices[i];a.taken=true;
        StageRoute r{mem.starts[a.startIndex],a.sequence};
        ensure(validTrial(d,r)&&!hasRepeatedCustomers(r),"18 output integrity");
        const double rc=price(d,r,y);
        ensure(std::abs(rc+a.gain)<1e-5,"18 reduced cost");
        if(rc>=-tol||(y.ng?!ngRouteAllowed(r,*y.ng,y.context):!routeAllowed(r,y.context))){++mem.rejected;continue;}
        for(int j:mem.rows[i])freq[largest+j]++;
        ++mem.submitted;
        if(a.position>=0)++mem.withFresh;
        if(w.routes.is_open())w.routes<<d.stage.stageId<<','<<mem.rounds<<','<<r.startKey<<','<<routeKey(r.customerSequence)<<','<<rc<<'\n';
        send.emplace_back(std::move(r));
    }
    mem.selection+=sec(st);
}
// A seed determines its own neighborhood. Drop one stop, insert the
// new request, or move the entire residual sequence to another start.
// Neighbors may have a nonnegative initial RC. Price them only after LP update.
// Apply edit deltas on the current RMP, then materialize competitive neighbors.
// This is an optional heuristic screen. Recovered columns are always checked
// from scratch, with the same sign, resource and ng tests as eager expansion.
void priceNeighbors(const StageData& d,const RmpDuals& y,Routes& send){
    auto t=Tick::now();
    const int fresh=*w.fresh.begin(),x=d.index.at(fresh),sink=d.n()+1;
    const double yx=y.customers.at(fresh);
    const auto& dx=d.distances;
    std::map<Key,double> offered;
    auto consider=[&](int k,Seq q){
        Key id{k,std::move(q)};
        if(mem.sent.contains(id)||offered.contains(id))return;
        StageRoute r{k,id.second};++w.z.attempted;
        const double rc=price(d,r,y);
        if(rc>=-tol||!validTrial(d,r))return;
        ++w.z.valid;
        if(y.ng?!ngRouteAllowed(r,*y.ng,y.context):!routeAllowed(r,y.context))return;
        offered.emplace(std::move(id),rc);
    };
    std::vector<int> idx;
    for(const auto& a:mem.choices)if(a.taken){
        const int key=mem.starts[a.startIndex],n=int(a.sequence.size());
        auto& first=d.sourceDistances.at(key);
        double base=a.fee;
        double scale=std::abs(base);
        idx.resize(n+2);idx[0]=0;idx[n+1]=sink;
        for(int j=0;j<n;++j){
            int id=a.sequence[j];idx[j+1]=d.index.at(id);
            double v=y.customers.at(id);base-=v;scale+=std::abs(v);
        }
        const auto ext=[&](int k){return k?y.externalStarts.at(k):0.;};
        // Send numerical borderline cases to full recomputation.
        const double pad=1.e-6+std::numeric_limits<double>::epsilon()*(16*n+16)*(scale+std::abs(ext(key))+std::abs(yx));
        for(auto k:mem.starts)if(k!=key&&base-ext(k)+d.sourceDistances.at(k)[idx[1]]-first[idx[1]]<pad)
            consider(k,a.sequence);
        base-=ext(key);
        auto arc=[&](int i,int j){return i?dx[i][j]:first[j];};
        for(int j=0;j<=n;++j){
            int l=idx[j],v=idx[j+1];
            if(a.position<0&&base-yx+arc(l,x)+arc(x,v)-arc(l,v)<pad){
                auto q=a.sequence;q.insert(q.begin()+j,fresh);consider(key,std::move(q));
            }
            if(n>1&&j<n){
                int r=idx[j+2];
                if(base+y.customers.at(a.sequence[j])+arc(l,r)-arc(l,v)-arc(v,r)<pad){
                    auto q=a.sequence;q.erase(q.begin()+j);consider(key,std::move(q));
                }
            }
        }
    }
    std::vector<std::pair<double,const Key*>> order;
    for(auto& [k,rc]:offered)order.emplace_back(rc,&k);
    std::sort(order.begin(),order.end(),[](const auto& a,const auto& b){
        return a.first==b.first?*a.second<*b.second:a.first<b.first;
    });
    for(auto [rc,k]:order){
        if(int(send.size())>=budget)break;
        StageRoute r{k->first,k->second};
        ensure(!hasRepeatedCustomers(r)&&price(d,r,y)<-tol,"18 deferred neighborhood integrity");
        mem.sent.insert(*k);++mem.submitted;
        if(std::find(k->second.begin(),k->second.end(),fresh)!=k->second.end())++mem.withFresh;
        if(w.routes.is_open())w.routes<<d.stage.stageId<<','<<mem.rounds<<','<<r.startKey<<','<<routeKey(r.customerSequence)<<','<<rc<<'\n';
        send.emplace_back(std::move(r));
    }
    mem.selection+=sec(t);
}
void expand(const StageData& d,const RmpDuals& y,Routes& send){
    if(deferred){priceNeighbors(d,y,send);return;}
    auto t=Tick::now();
    int fresh=*w.fresh.begin();
    if(mem.rounds==2){
        std::set<Key> pool;
        for(auto& a:mem.choices)if(a.taken){
            int key=mem.starts[a.startIndex];
            for(int k:mem.starts)if(k!=key)pool.emplace(k,a.sequence);
            int length=int(a.sequence.size());
            if(length>1)for(int i=0;i<length;++i){
                auto q=a.sequence;q.erase(q.begin()+i);pool.emplace(key,std::move(q));
            }
            if(a.position<0)for(int i=0;i<=length;++i){
                auto q=a.sequence;q.insert(q.begin()+i,fresh);pool.emplace(key,std::move(q));
            }
        }
        for(const auto& [key,q]:pool){
            StageRoute r{key,q};++w.z.attempted;
            if(!validTrial(d,r))continue;
            ++w.z.valid;mem.families.emplace_back(std::move(r));
        }
    }
    std::vector<std::pair<double,int>> byRC;
    for(int i=0;i<int(mem.families.size());++i){
        auto& r=mem.families[i];
        if(r.customerSequence.empty())continue;
        auto rc=price(d,r,y);
        if(rc<-tol)byRC.emplace_back(rc,i);
    }
    std::sort(byRC.begin(),byRC.end());
    for(auto [rc,i]:byRC){
        if(int(send.size())>=budget)break;
        auto& r=mem.families[i];
        if(y.ng?!ngRouteAllowed(r,*y.ng,y.context):!routeAllowed(r,y.context))continue;
        ensure(validTrial(d,r)&&!hasRepeatedCustomers(r)&&price(d,r,y)<-tol,"18 expansion integrity");
        if(std::find(r.customerSequence.begin(),r.customerSequence.end(),fresh)!=r.customerSequence.end())++mem.withFresh;
        ++mem.submitted;
        if(w.routes.is_open())w.routes<<d.stage.stageId<<','<<mem.rounds<<','<<r.startKey<<','<<routeKey(r.customerSequence)<<','<<rc<<'\n';
        send.push_back(r);r.customerSequence.clear();
    }
    mem.selection+=sec(t);
}
bool supply(const StageData& d,DVRP_RmpController& rmp,const RmpLpResult& lp,bool late,bool exact){
    auto& z=w.z;
    if(z.method=="cold"||late||z.done||d.stage.stageId==0||w.fresh.size()!=1||lp.softBoxActive)return false;
    if(!lp.duals||lp.relaxCapacity||lp.duals->heuristicOnly||!lp.duals->branches.empty()||
       !lp.duals->cutDuals.empty()||!lp.duals->capacityDuals.empty()){z.done=true;return false;}
    if(!w.ready){
        auto t=Tick::now();z.initialCols=rmp.columns().size();z.firstVal=*lp.objective;
        construct(d,*lp.duals);learn(d);
        if(neighborhood)induce(d);
        if(choice.net)makeGraph(d,choice.net,choice.width,choice.both,choice.model,choice.quota,true);
        Early9::build(d,lp,false,exact);z.build+=sec(t);w.ready=true;
    }
    z.lastVal=*lp.objective;
    if(mem.rounds>=batchLimit){z.done=true;return false;}
    auto t=Tick::now();Routes routes;++mem.rounds;
    if(repair&&mem.rounds>1)expand(d,*lp.duals,routes);
    else choose(d,*lp.duals,routes);
    auto first=rmp.columns().size();
    if(!routes.empty())rmp.addRoutes(routes);
    size_t actual=rmp.columns().size()-first;
    for(size_t i=first;i<first+actual;++i){
        const auto& q=rmp.columns()[i].route.customerSequence;
        if(std::find(q.begin(),q.end(),*w.fresh.begin())==q.end())++z.addedH;else ++z.addedD;
    }
    z.add+=sec(t);
    if(!actual){z.done=true;return false;}
    ++z.calls;return true;
}
void report(const StageProblem& s){
    if(!enabled()||!w.replay)return;
    std::ofstream f("rebuild.csv");
    f<<"stage,mode,source,old_sequences,actions,rounds,offered,new_client,rejected,generate_s,network_s,select_s\n"
     <<std::setprecision(12)<<s.stageId<<','<<mode<<','<<domain<<','<<mem.gen<<','<<mem.candidates<<','<<mem.rounds<<','
     <<mem.submitted<<','<<mem.withFresh<<','<<mem.rejected<<','<<mem.generate<<','<<mem.neural<<','<<mem.selection<<'\n';
}
}

