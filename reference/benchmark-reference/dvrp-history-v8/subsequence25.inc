// Root cost LP only. Each elementary, capacity-feasible edit defines a DAG
// with the same start. Deletion preserves capacity, but not necessarily time
// feasibility: distances are rounded. Closure still requires exact pricing.
struct NoSubsequenceTrace25 {
    void operator()(int,const StageRoute&,double)const{}
};

template<class Submit,class Trace=NoSubsequenceTrace25>
void subsequencePrice(const StageData& d,const RmpDuals& y,int cap,
                      const std::set<Key>& have,Submit submit,Trace trace={}){
    const int limit=std::min(cap,int(st.candidates.size()));
    if(limit<=0)return;
    ensure(root&&w.fresh.size()==1&&y.stageId==d.stage.stageId&&y.phase==RmpPhase::Cost&&
           !y.heuristicOnly&&!y.relaxCapacity&&y.branches.empty()&&y.cutDuals.empty()&&
           y.capacityDuals.empty(),"invalid subsequence prices");
    constexpr double eps=1.e-8;
    const auto& s=d.stage;
    const int sink=d.n()+1;
    std::vector<double> dual(sink);
    for(int i=1;i<sink;++i)dual[i]=y.customers.at(s.customers[i-1].id);

    // Exclude returns already submitted this round. Matching prefixes can
    // extend past a forbidden terminal. State -1 has no forbidden suffix.
    // Distinct starts have separate subtrees. Existing RMP columns should
    // not be negative under true prices, so exclude them lazily on a hit.
    struct Link { int id,child,sibling; bool terminal; };
    std::vector<Link> trie;
    trie.reserve(1+limit*5);
    trie.push_back({-1,-1,-1,false});
    auto step=[&](int parent,int id){
        if(parent<0)return -1;
        for(int i=trie[parent].child;i>=0;i=trie[i].sibling)
            if(trie[i].id==id)return i;
        return -1;
    };
    auto append=[&](int parent,int id){
        int v=step(parent,id);
        if(v>=0)return v;
        v=int(trie.size());
        trie.push_back({id,-1,trie[parent].child,false});
        trie[parent].child=v;
        return v;
    };

    // Indices into one reusable arena avoid route copies in the inner loop.
    struct Label { double leave,rc; int v,prev,match; };
    std::vector<Label> labels;
    labels.reserve(96);
    Key key;
    auto& q=key.second;
    q.reserve(16);
    for(int rank=0;rank<limit;++rank){
        const auto& parent=st.candidates[rank].r;
        const auto& order=parent.customerSequence;
        if(order.size()<2)continue;
        const int k=parent.startKey;
        key.first=k;
        const auto& src=d.sourceDistances.at(k);
        double initial=s.originStart.startTime,offset=0.;
        if(k){
            auto it=std::find_if(s.externalStarts.begin(),s.externalStarts.end(),
                                 [k](const StartSpec& a){return a.startKey==k;});
            ensure(it!=s.externalStarts.end(),"subseq start");
            initial=it->startTime;
            offset=-y.externalStarts.at(k);
        }
        for(;;){
            labels.clear();
            const int start=step(0,k);
            double best=-tol;
            int last=-1,prev=-1;
            for(int pos=0;pos<int(order.size());++pos){
                const int id=order[pos],v=d.index.at(id);
                const auto& stop=s.customers[v-1];
                const double back=d.distances[v][sink];
                const bool more=pos+1<int(order.size());
                const int first=int(labels.size());
                if(more){
                    const double time=std::max(initial+src[v],stop.readyTime);
                    if(time<=stop.dueDate+eps)
                        labels.push_back({time+stop.serviceTime,offset+(src[v]-dual[v]),v,-1,step(start,id)});
                }
                for(int p=0;p<first;++p){
                    const auto a=labels[p];
                    const double leg=d.distances[a.v][v];
                    const double time=std::max(a.leave+leg,stop.readyTime);
                    if(time>stop.dueDate+eps)continue;
                    const double leave=time+stop.serviceTime,rc=a.rc+(leg-dual[v]);
                    const int match=step(a.match,id);
                    // Test the return before dominance: a singleton cannot
                    // return. With only one event a pair retains an old stop.
                    if(rc+back<best&&leave+back<=s.returnDepot.deadline+eps&&
                       (match<0||!trie[match].terminal)){
                        best=rc+back;last=id;prev=p;
                    }
                    if(more)labels.push_back({leave,rc,v,p,match});
                }
                if(int(labels.size())<=first+1)continue;
                // Only an unrestricted prefix can dominate a different
                // prefix. Matched prefixes have different forbidden futures.
                std::sort(labels.begin()+first,labels.end(),[](const Label& a,const Label& b){
                    return std::tie(a.leave,a.rc,a.match,a.prev)<std::tie(b.leave,b.rc,b.match,b.prev);
                });
                int out=first;
                double freeCost=std::numeric_limits<double>::infinity();
                for(int j=first;j<int(labels.size());++j){
                    const auto a=labels[j];
                    if(a.rc>=freeCost)continue;
                    if(a.match<0)freeCost=a.rc;
                    labels[out++]=a;
                }
                labels.resize(out);
            }
            if(prev<0)break;
            q.clear();q.push_back(last);
            for(int p=prev;p>=0;p=labels[p].prev)q.push_back(s.customers[labels[p].v-1].id);
            std::reverse(q.begin(),q.end());
            int leaf=append(0,k);
            for(int id:q)leaf=append(leaf,id);
            ensure(!trie[leaf].terminal,"repeated subseq");
            trie[leaf].terminal=true;
            if(have.contains(key))continue;
            StageRoute r{k,std::move(q)};
            const double rc=price(d,r,y);
            ensure(rc<-tol&&std::abs(rc-best)<1.e-6&&validTrial(d,r),"invalid subseq");
            trace(rank,r,rc); // zero-based rank in st.candidates
            submit(r,rc);
            q=std::move(r.customerSequence);
            break;
        }
    }
}
