// This code only prepares the initial root columns. No projected or
// predicted price is copied into the master, a bound, or later pricing.
bool historyAvailable26(const StageData& d,int event){
    const auto& old=w.past;
    if(old.seen.contains(event)||old.dual.contains(event))return false;
    for(const auto& v:d.stage.customers)if(v.id!=event){
        auto it=old.dual.find(v.id);
        if(it==old.dual.end()||!std::isfinite(it->second)||!old.seen.contains(v.id))return false;
    }
    return true;
}

void prepare26(const StageData& d,int event,const Routes& prior,const Routes& starter,
               Routes& additional,std::set<Key>& seen){
    const auto& old=w.past;
    const int n=d.n(),cap=std::min(160,batch*n+4);
    Completion measure{d,event};
    auto cover=[](const StageRoute& r){
        Key k{r.startKey,r.customerSequence};
        std::sort(k.second.begin(),k.second.end());
        return k;
    };
    std::map<Key,double> cost;
    for(const auto& r:starter)cost.emplace(cover(r),measure.distance(r));
    // The old route before insertion (normally only one differs) is a
    // common control. Its empty and singleton cases are in the native basis.
    for(const auto& r:prior)if(r.customerSequence.size()>=2){
        cost.emplace(cover(r),measure.distance(r));
        if(seen.emplace(r.startKey,r.customerSequence).second)additional.push_back(r);
    }
    ensure(additional.size()<=1,"inconsistent old route before insertion");
    if(family26=="plan")return;

    history26::Context a;
    auto& g=a.d;
    Seq id(n+1),original(n+1),local(n+1);
    for(int j=1;j<=n;++j)id[j]=d.stage.customers.at(j-1).id;
    std::sort(id.begin()+1,id.end());
    g.deadline=d.stage.returnDepot.deadline;
    g.stop.resize(n+1);
    g.leg.resize(n+1,std::vector<double>(n+1));
    for(int i=1;i<=n;++i){
        int t=original[i]=d.index.at(id[i]);
        local[t]=i;
        auto& c=d.stage.customers[t-1];
        if(c.id==event)g.event=i;
        g.stop[i]={double(c.demand),double(c.readyTime),double(c.dueDate),double(c.serviceTime),
                   c.id==event?0.:old.dual.at(c.id)};
    }
    for(int i=1;i<=n;++i){
        g.leg[i][0]=d.distances[original[i]][n+1];
        for(int j=1;j<=n;++j)if(i!=j)g.leg[i][j]=d.distances[original[i]][original[j]];
    }
    std::map<int,const StartSpec*> src{{0,&d.stage.originStart}};
    std::map<int,int> idx;
    for(auto& s:d.stage.externalStarts)ensure(src.emplace(s.startKey,&s).second,"duplicate start");
    for(auto [k,p]:src){
        idx[k]=int(g.origin.size());
        const auto& os=d.sourceDistances.at(k);
        auto& v=g.origin.emplace_back();
        v.key=k;v.time=p->startTime;v.capacity=p->remainingCapacity;
        v.to.resize(n+1);v.to[0]=os[n+1];
        for(int j=1;j<=n;++j)v.to[j]=os[original[j]];
    }
    for(auto& r:prior){
        auto& b=a.plan.emplace_back();
        b.start=idx.at(r.startKey);
        for(int c:r.customerSequence)b.q.push_back(local[d.index.at(c)]);
    }
    std::set<Seq> distinct;
    auto read=[&](const Routes& history){
        for(const auto& r:history){
            Seq order;
            for(int c:r.customerSequence){
                ensure(c!=event,"new stop in previous history");
                auto it=d.index.find(c);
                if(it==d.index.end())continue;
                const int i=local[it->second];
                if(std::find(order.begin(),order.end(),i)==order.end())order.push_back(i);
            }
            if(!order.empty()&&distinct.insert(order).second)a.orders.emplace_back(std::move(order));
        }
    };
    read(old.plan);read(old.pool);
    a.validate();
    g.bounds();
    const auto b=a.anchor();
    ensure(b.dispatch.size()==starter.size(),"different insertion sizes");
    for(int j=0;j<int(starter.size());++j){
        const auto& p=b.dispatch[j];const auto& r=starter[j];
        ensure(p.start==idx.at(r.startKey)&&r.customerSequence.size()==p.q.size(),"different insertion");
        for(int h=0;h<int(p.q.size());++h)
            ensure(id[p.q[h]]==r.customerSequence[h],"different insertion order");
    }
    const auto orders=a.maximal();
    st.parents=int(a.orders.size());
    st.variants=int(orders.size());
    if(orders.empty())return;
    auto value=b.credit;
    if(mode=="net"){
        auto t=Tick::now();
        auto change=model26.predict(history26::Graph(a,b));
        const double factor=family26=="guide"?.9:1.;
        for(int i=0;i<a.m();++i)value[i]+=factor*b.unit*change[i];
        st.infer+=sec(t);
        ++st.net;
    }
    for(int j=1;j<=n;++j)g.stop[j].dual=value[j-1];
    for(int j=1;j<int(g.origin.size());++j)g.origin[j].dual=value[a.external(j)];
    if(detail){
        for(int i=0;i<a.m();++i){
            const int key=i<n?id[i+1]:-g.origin[i-n+1].key;
            valueLog26<<d.stage.stageId<<','<<key<<','<<b.credit[i]<<','<<value[i]<<','<<b.unit<<'\n';
        }
    }

    struct Offer {
        long long bin;
        int order;
        StageRoute route;
        double cost,rank;
        bool fresh;
    };
    std::vector<Offer> pool;
    pool.reserve(orders.size());
    history26::Repair engine;
    for(int j:orders){
        auto ans=engine.solve(g,a.orders[j],1);
        // A truncated search is only heuristic, even on this old order.
        // Do not claim an optimal subsequence or use a partial result.
        if(ans.cut){if(detail)trimLog26<<d.stage.stageId<<','<<j<<'\n';continue;}
        if(!std::isfinite(ans.value))continue;
        ensure(ans.key>=0&&ans.seq.size()>=2,"unidentified multi-stop repair");
        StageRoute r;
        r.startKey=ans.key;
        for(int i:ans.seq)r.customerSequence.push_back(id.at(i));
        ensure(validTrial(d,r),"infeasible witness for history proposal");
        const double c=measure.distance(r);
        double score=c-g.origin.at(idx.at(r.startKey)).dual;
        for(int i:ans.seq)score-=g.stop.at(i).dual;
        ensure(std::isfinite(score)&&std::abs(score-ans.value)<1.e-6,"wrong repair score");
        pool.push_back({std::llround(ans.value*1.e7),j,std::move(r),c,ans.value,ans.containsEvent});
    }
    std::sort(pool.begin(),pool.end(),[](const Offer& p,const Offer& q){
        return std::tie(p.bin,p.route.startKey,p.route.customerSequence,p.order)<
               std::tie(q.bin,q.route.startKey,q.route.customerSequence,q.order);
    });
    for(auto& p:pool){
        auto key=cover(p.route);
        auto it=cost.find(key);
        if(it!=cost.end()&&it->second<=p.cost+1.e-7)continue;
        cost[std::move(key)]=p.cost;
        auto& e=st.candidates.emplace_back();
        e.parent=p.order;e.r=std::move(p.route);e.fresh=p.fresh;e.cost=p.cost;
        if(detail)keptLog<<d.stage.stageId<<','<<e.parent<<','<<e.r.startKey<<','
                         <<routeKey(e.r.customerSequence)<<','<<e.cost<<','<<p.rank<<','<<e.fresh<<",0\n";
        if(int(st.candidates.size())>=cap)break;
    }
    st.kept=int(st.candidates.size());
}
