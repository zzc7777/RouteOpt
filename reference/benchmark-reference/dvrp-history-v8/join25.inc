// A single learned shortlist supplies parents, not arcs. After the initial
// column injection, each left parent may donate one prefix. A partner
// supplies an ordered suffix (or the reversed prefix of that route).
// The event may already be on one side, or be the junction between them.
// All comparisons use the current unperturbed LP, never next-stage prices.
struct JoinPricing {
    const StageData& d;
    const RmpDuals& y;
    const int event,limit;
    struct End {
        routeOptLong used;
        Seq seq;
        int rank,first;
        bool reverse;
        double latest,load,rc;
    };
    struct Choice {
        StageRoute r;
        int left=-1,cut=0,right=-1,suffix=0;
        bool reverse=false,via=false;
        double rc=-tol;
    };
    std::vector<End> tails;
    std::vector<double> dual;
    std::map<int,const StartSpec*> starts;
    JoinPricing(const StageData& data,const RmpDuals& price,int x,int count):
        d(data),y(price),event(x),limit(std::min(count,int(st.candidates.size()))),dual(d.n()+1){
        starts[0]=&d.stage.originStart;
        for(auto& k:d.stage.externalStarts)starts[k.startKey]=&k;
        for(int i=1;i<=d.n();++i)dual[i]=y.customers.at(d.stage.customers[i-1].id);
        // Sharing a suffix is common in the old pool. Its original vehicle
        // does not enter the new route. Keep the best-ranked witness.
        std::set<Seq> seen;
        for(int i=0;i<limit;++i){
            auto& q=st.candidates[i].r.customerSequence;
            for(int rev=0;rev<=int(join=="J");++rev){
                int next=d.n()+1;
                double load=0.,cost=0.,t=d.stage.returnDepot.deadline;
                routeOptLong used;
                Seq seq;
                for(int j=0;j<int(q.size());++j){
                    int id=rev?q[j]:q[q.size()-1-j],v=d.index.at(id);
                    auto& stop=d.stage.customers[v-1];
                    auto dist=d.distances[v][next];
                    load+=stop.demand;t=std::min(stop.dueDate,t-stop.serviceTime-dist);
                    if(t<stop.readyTime-1.e-8)break;
                    cost+=dist-dual[v];next=v;used.set(v);
                    seq.insert(seq.begin(),id);
                    if((j||v!=event)&&seen.insert(seq).second)
                        tails.push_back({used,seq,i,v,rev!=0,t,load,cost});
                }
            }
        }
    }
    void priceOne(int rank,Choice& best,const std::set<Key>& have)const{
        auto& a=st.candidates[rank];
        auto& r=a.r;
        auto& left=r.customerSequence;
        auto& start=*starts.at(r.startKey);
        auto& x=d.stage.customers[event-1];
        double cost=r.startKey?-y.externalStarts.at(r.startKey):0.,load=0.,t=start.startTime;
        int last=0;
        routeOptLong used;
        for(int i=0;i<int(left.size());++i){
            int v=d.index.at(left[i]);used.set(v);
            auto& stop=d.stage.customers[v-1];
            double leg=last?d.distances[last][v]:d.sourceDistances.at(r.startKey)[v];
            load+=stop.demand;cost+=leg-dual[v];last=v;
            t=std::max(t+leg,stop.readyTime)+stop.serviceTime;
            if(i==0&&v==event)continue;
            const double available=start.remainingCapacity+1.e-8-load;
            double tNew=std::max(t+d.distances[v][event],x.readyTime);
            bool canInsert=!used.test(event)&&x.demand<=available&&tNew<=x.dueDate+1.e-8;
            double depart=tNew+x.serviceTime;
            double added=d.distances[v][event]-dual[event];
            for(auto& end:tails){
                if(end.load>available||a.parent==st.candidates[end.rank].parent||
                    (end.used & used).any())continue;
                // One side retains at least two old customers. Do not
                // recreate a static pair of singletons from arbitrary IDs.
                if(i+1+int(end.seq.size())-int(used.test(event)||end.used.test(event))<3)continue;
                const double c=cost+end.rc;
                auto test=[&](bool via,double est,double ready){
                    if(est>=best.rc-1.e-8||ready>end.latest+1.e-8)return;
                    StageRoute trial{r.startKey,Seq(left.begin(),left.begin()+i+1)};
                    if(via)trial.customerSequence.push_back(x.id);
                    auto& q=trial.customerSequence;q.insert(q.end(),end.seq.begin(),end.seq.end());
                    if(have.contains({r.startKey,q}))return;
                    best={std::move(trial),rank,i+1,end.rank,int(end.seq.size()),end.reverse,via,est};
                };
                auto direct=d.distances[v][end.first];
                test(false,c+direct,t+direct);
                if(canInsert&&!end.used.test(event)&&end.load+x.demand<=available){
                    auto second=d.distances[event][end.first];
                    test(true,c+added+second,depart+second);
                }
            }
        }
    }
    std::vector<Choice> run(int cap,std::set<Key>& have)const{
        std::vector<Choice> out;
        for(int j=0;j<int(st.candidates.size())&&int(out.size())<cap;++j){
            auto& r=st.candidates[j].r;
            Choice best;
            double rc=price(d,r,y);
            if(rc<-tol&&!have.contains({r.startKey,r.customerSequence})){
                best.left=j;best.r=r;best.rc=rc;
            }
            if(j<limit)priceOne(j,best,have);
            if(best.left<0)continue;
            auto& q=best.r;
            double checked=price(d,q,y);
            ensure(checked<-tol&&std::abs(best.rc-checked)<1.e-5&&validTrial(d,q),"invalid joined column");
            best.rc=checked;
            if(best.right>=0){
                ++st.joined;
                st.flipped+=best.reverse;st.bridge+=best.via;
                if(detail)
                    joinLog<<d.stage.stageId<<','<<st.calls<<','<<q.startKey<<','<<routeKey(q.customerSequence)
                        <<','<<best.left<<','<<best.cut<<','<<best.right<<','<<best.suffix<<','<<best.reverse<<','<<best.via<<'\n';
            }
            ensure(have.emplace(q.startKey,q.customerSequence).second,"repeated repair");
            out.push_back(std::move(best));
        }
        return out;
    }
};
