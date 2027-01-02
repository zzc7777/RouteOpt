// A parent is an already checked repair of one real previous column.
// Test the same ordered visit list with at most one other pending customer
// transferred from the previous dispatch. No second model, no private list
// of future stops, and no change to the exact pricing problem.
template<class Submit>
void transferPrice25(const StageData& d,const RmpDuals& y,int cap,
                     std::set<Key>& have,Submit submit){
    const int n=d.n(),last=n+1;
    const int x=*w.fresh.begin();
    if(detail){
        for(const auto& [i,v]:y.customers)
            movePriceLog<<d.stage.stageId<<','<<st.calls<<','<<i<<','<<v<<'\n';
        for(const auto& [k,v]:y.externalStarts)
            movePriceLog<<d.stage.stageId<<','<<st.calls<<','<<-k<<','<<v<<'\n';
    }
    std::map<int,const StartSpec*> starts;
    starts[0]=&d.stage.originStart;
    for(const auto& v:d.stage.externalStarts)starts.emplace(v.startKey,&v);
    Seq available;
    std::vector<double> dual(n+1);
    for(const auto& r:w.past.plan)for(int id:r.customerSequence){
        auto it=d.index.find(id);
        if(it==d.index.end())continue;
        ensure(id!=x,"transfer without a previous stop");
        available.push_back(it->second);
        dual[it->second]=y.customers.at(id);
    }
    std::sort(available.begin(),available.end());
    ensure(std::adjacent_find(available.begin(),available.end())==available.end(),"duplicate donor stop");
    std::vector<unsigned char> seen(n+1);
    Seq q(n+2);
    std::vector<double> latest(n+2);
    int sent=0;
    const int count=int(st.candidates.size());
    for(int j=0;j<count&&sent<cap;++j){
        const auto& parent=st.candidates[j].r;
        const auto& seq=parent.customerSequence;
        const int k=parent.startKey;
        const double old=price(d,parent,y);
        const bool direct=old<-tol&&!have.contains({k,seq});
        double best=direct?old:-tol;
        int moved=0;
        StageRoute chosen;
        if(j<cap){
            const auto& origin=*starts.at(k);
            const auto& src=d.sourceDistances.at(k);
            const int m=int(seq.size());
            std::fill(seen.begin(),seen.end(),0);
            q[0]=0;q[m+1]=last;
            latest[m+1]=d.stage.returnDepot.deadline;
            double load=0.;
            for(int i=m;i>=1;--i){
                int a=q[i]=d.index.at(seq[i-1]);
                seen[a]=1;
                const auto& v=d.stage.customers[a-1];
                latest[i]=std::min(v.dueDate,latest[i+1]-d.distances[a][q[i+1]]-v.serviceTime);
                load+=v.demand;
            }
            double t=origin.startTime;
            for(int i=0;i<=m;++i){
                const auto& leg=i?d.distances[q[i]]:src;
                const int b=q[i+1];
                for(int a:available){
                    if(seen[a])continue;
                    const auto& v=d.stage.customers[a-1];
                    if(load+v.demand>origin.remainingCapacity+1.e-8)continue;
                    const double join=d.distances[a][b];
                    const double estimate=old-dual[a]+leg[a]+join-leg[b];
                    if(estimate>=best)continue;
                    const double at=std::max(t+leg[a],v.readyTime);
                    if(at>v.dueDate+1.e-8||at+v.serviceTime+join>latest[i+1]+1.e-8)continue;
                    auto child=parent;
                    child.customerSequence.insert(child.customerSequence.begin()+i,v.id);
                    if(have.contains({k,child.customerSequence}))continue;
                    const double rc=price(d,child,y);
                    if(rc>=best)continue;
                    best=rc;moved=v.id;chosen=std::move(child);
                }
                if(i<m){
                    const auto& v=d.stage.customers[b-1];
                    t=std::max(t+leg[b],v.readyTime)+v.serviceTime;
                }
            }
        }
        if(!moved&&!direct)continue;
        const auto& r=moved?chosen:parent;
        ensure(best<-tol&&have.emplace(k,r.customerSequence).second,"duplicate transfer");
        if(moved){
            ++st.derived;
            if(detail)moveLog<<d.stage.stageId<<','<<st.calls<<','<<k<<','
                              <<routeKey(r.customerSequence)<<','<<j<<','<<moved<<'\n';
        }
        submit(r,best);
        ++sent;
    }
}
