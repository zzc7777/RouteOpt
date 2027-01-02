// Inside MemoryExperiment. Every action retains the old route as an ordered subsequence
// after removing the single displaced rider. No graph mask or predicted dual.
namespace Repair24 {
constexpr int F=32,H=24;
using Features=std::array<float,F>;
using Vec=std::array<float,H>;
struct Metrics {double dist{},waiting{},slack{},room{},arrival{},prev{},next{},finish{};};
struct Edit {
    StageRoute route;
    int index{},out{},in{},gap{};
    double delta{},cost{},score{};
    Metrics info;
    Features x{};
    Vec hidden{};
};
using Actions=std::vector<Edit>;
struct Counters{
    int calls{},first{},second{},completed{},shifted{},unique{},accepted{},net{},base{},fallback{};
    double infer{},cost{-1.};
};
thread_local Counters stats;
thread_local std::string mode;
thread_local int width;
thread_local std::ofstream log,plans,submitted;
thread_local bool trace=false,initial=false,paired=false,changesOnly=false;

struct Policy {
    // Each query is a set of feasible edits to an existing plan. The attention
    // context summarizes alternatives; outputs refer to complete edits, never arcs.
    float w1[H*F],b1[H],attention[H],w2[H*H*2],b2[H],out[H];
    void load(const std::string& name){
        std::ifstream f(name);std::string id;int d{},h{};f>>id>>d>>h;
        ensure(id==(paired?"PAIR24":"EDIT24")&&d==F&&h==H,"edit model shape");
        auto read=[&](auto& a){for(float& v:a){f>>v;ensure(f&&std::isfinite(v),"bad model");}};
        read(w1);read(b1);read(attention);read(w2);read(b2);read(out);
        ensure(!(f>>id),"extra weights");
    }
    static float dot(const float* a,const float* b,int n){
        float z=0;for(int i=0;i<n;++i)z+=a[i]*b[i];return z;
    }
    void evaluate(Actions& rows) const{
        if(rows.empty())return;
        ++stats.net;
        auto start=Tick::now();
        float top=-1.e30f;
        for(auto& a:rows){
            for(int j=0;j<H;++j)a.hidden[j]=std::max(0.f,b1[j]+dot(&w1[j*F],a.x.data(),F));
            a.score=dot(attention,a.hidden.data(),H);
            top=std::max(top,static_cast<float>(a.score));
        }
        Vec context{},bias{};
        float total=0;
        for(auto& a:rows){
            float v=std::exp(static_cast<float>(a.score)-top);total+=v;
            for(int i=0;i<H;++i)context[i]+=v*a.hidden[i];
        }
        for(float& x:context)x/=total;
        for(int j=0;j<H;++j)bias[j]=b2[j]+dot(&w2[2*j*H+H],context.data(),H);
        for(auto& a:rows){
            float v=0;
            for(int j=0;j<H;++j)v+=out[j]*std::max(0.f,bias[j]+dot(&w2[2*j*H],a.hidden.data(),H));
            ensure(std::isfinite(v),"nonfinite edit policy");
            a.score=v;
        }
        stats.infer+=sec(start);
    }
};
thread_local Policy model;
void reset(){stats={};}
void init(){
    mode=option("HP_REPAIR24");
    if(mode.empty())return;
    ensure(w.configured=="record"&&option("HP_ARM10")=="A"&&
           (mode=="insert"||mode=="rule"||mode=="learn"||mode=="dump"),"isolated repair flags");
    initial=option("HP_INIT24")=="1";
    paired=option("HP_PAIR24")=="1";
    changesOnly=option("HP_CHANGE24")=="1";
    ensure(!initial||!changesOnly,"full cover required at initialization");
    ensure(!paired||(!initial&&mode!="insert"),"paired pricing only");
    width=std::stoi(option("HP_WIDTH24","12"));
    ensure(width>0&&width<=256,"repair width");
    if(mode=="dump"){ensure(w.replay,"training export must use masked snapshots");return;}
    if(mode=="learn")model.load(option("HP_MODEL24"));
    auto stream=[](std::ofstream& f,const std::string& name,const std::string& header){
        f.open(name);f.exceptions(std::ios::failbit|std::ios::badbit);f<<std::setprecision(17)<<header<<'\n';
    };
    stream(log,"repair.csv","stage,mode,width,calls,first,second,plans,moved,unique,accepted,net,infer,best,old,fallback,pair,changes");
    trace=option("HP_TRACE24")=="1";
    if(trace){
        stream(plans,"edits.csv","stage,moved,cost,plan,first_score,second_score");
        stream(submitted,"submitted.csv","stage,start,seq,rc,vehicle,customers");
    }
}
void report(const StageProblem& s){
    if(!log.is_open())return;
    // The recording carrier suppresses legacy supply during the solve. Audit
    // records distinguish it from cold (no handoff) after the solve.
    if(s.stageId)w.z.method=w.configured;
    auto& z=stats;
    log<<s.stageId<<','<<mode<<','<<width<<','<<z.calls<<','<<z.first<<','<<z.second<<','
        <<z.completed<<','<<z.shifted<<','<<z.unique<<','<<z.accepted<<','<<z.net<<','<<z.infer
        <<','<<z.cost<<','<<z.base<<','<<z.fallback<<','<<int(paired)<<','<<int(changesOnly)<<'\n'<<std::flush;
}

struct Engine {
    const StageData& d;
    const History& old;
    int fresh;
    const StageProblem& s;
    Routes base;
    std::map<int,const StartSpec*> anchors;
    std::vector<Metrics> original;
    double baseCost{},horizon,cap;
    struct Support{int count{},tight{}; double mass{};};
    std::map<Seq,Support> support;
    Actions first;
    std::map<int,Actions> other;
    Engine(const StageData& a,const History& h,int x):d(a),old(h),fresh(x),s(a.stage),
        horizon(std::max(1.,s.returnDepot.deadline)),cap(std::max(1.,s.originStart.remainingCapacity)){}
    const StageCustomer& client(int id) const {return s.customers.at(d.index.at(id)-1);}
    bool check(const StageRoute& r,Metrics& m,int incoming=-1)const{
        const auto& k=*anchors.at(r.startKey);
        int u=0;
        double t=k.startTime;
        m={};m.slack=horizon;m.room=k.remainingCapacity;
        const auto& source=d.sourceDistances.at(k.startKey);
        for(int id:r.customerSequence){
            int i=d.index.at(id);auto& c=s.customers[i-1];
            double v=u?d.distances[u][i]:source[i];m.dist+=v;t+=v;m.room-=c.demand;
            if(t>c.dueDate+1.e-8||m.room<-1.e-8)return false;
            if(id==incoming){m.arrival=t;m.prev=v;}
            if(u&&s.customers[u-1].id==incoming)m.next=v;
            m.slack=std::min(m.slack,c.dueDate-t);m.waiting+=std::max(0.,c.readyTime-t);
            t=std::max(t,c.readyTime)+c.serviceTime;u=i;
        }
        auto back=u?d.distances[u][d.n()+1]:source[d.n()+1];
        if(u&&s.customers[u-1].id==incoming)m.next=back;
        m.finish=t+back;m.dist+=back;m.slack=std::min(m.slack,s.returnDepot.deadline-m.finish);
        return m.slack>=-1.e-8;
    }
    bool project(){
        std::map<int,int> byCommit;
        std::set<int> seen,used;
        anchors[0]=&s.originStart;
        for(auto& k:s.externalStarts){
            if(!anchors.emplace(k.startKey,&k).second||!byCommit.emplace(k.locationCustomerId,k.startKey).second)return false;
        }
        for(auto& r:old.plan){
            auto& q=r.customerSequence;
            auto i=std::find_if(q.begin(),q.end(),[&](int v){return d.index.contains(v);});
            if(i==q.end())continue;
            int key=r.startKey;
            if(i!=q.begin()){
                auto j=byCommit.find(*(i-1));
                if(j==byCommit.end())return false;
                key=j->second;
            }
            if(!anchors.contains(key)||(key&&!used.insert(key).second))return false;
            for(auto j=i;j!=q.end();++j)
                if(*j==fresh||!d.index.contains(*j)||!seen.insert(*j).second)return false;
            base.push_back({key,Seq(i,q.end())});
        }
        if(seen.size()+1!=s.customers.size()||!d.index.contains(fresh))return false;
        for(auto& k:s.externalStarts)if(!used.contains(k.startKey))base.push_back({k.startKey,{}});
        base.push_back({0,{}}); // one extra origin slot, never submitted empty
        original.resize(base.size());
        for(size_t i=0;i<base.size();++i){
            if(!check(base[i],original[i]))return false;
            baseCost+=original[i].dist;
        }
        stats.base=static_cast<int>(base.size())-1;
        return true;
    }
    void memory(){
        // Only a prior for a concrete, intact sequence (not an edge heatmap).
        for(size_t j=0;j<old.pool.size();++j){
            Seq seq;
            for(int id:old.pool[j].customerSequence)if(d.index.contains(id))seq.push_back(id);
            if(seq.empty())continue;
            auto& a=support[seq];a.count++;a.tight+=old.rc[j]<=tol;a.mass+=old.weight[j];
        }
    }
    void extend(int idx,int in,int out,Actions& options){
        const auto& r=base[idx];
        Seq rem=r.customerSequence;
        if(out)rem.erase(std::find(rem.begin(),rem.end(),out));
        for(int j=0;j<=int(rem.size());++j){
            Edit a;
            a.index=idx;a.in=in;a.out=out;a.gap=j;
            a.route={r.startKey,rem};
            a.route.customerSequence.insert(a.route.customerSequence.begin()+j,in);
            if(!check(a.route,a.info,in))continue;
            a.cost=a.delta=a.info.dist-original[idx].dist;
            options.push_back(std::move(a));
        }
    }
    void representation(Edit& a,const Actions* continuation){
        auto& r=a.route;auto& m=a.info;auto& before=original[a.index];
        auto& b=base[a.index];const auto& c=client(a.in);auto& k=*anchors.at(r.startKey);
        double nxt=0,alt=0,sl=0;int count=0;
        if(continuation){
            count=int(continuation->size());nxt=continuation->front().delta;
            alt=count>1?(*continuation)[1].delta:nxt;sl=continuation->front().info.slack;
        }
        a.cost=a.delta+nxt;
        auto history=r.customerSequence;
        if(a.in==fresh)history.erase(history.begin()+a.gap);
        Support u;
        if(auto j=support.find(history);j!=support.end())u=j->second;
        const double len=static_cast<double>(r.customerSequence.size());
        // Global time and capacity normalized by the physical horizon and vehicle size.
        auto put=[&,j=0](double v)mutable{a.x[j++]=static_cast<float>(v);};
        put(a.in==fresh);put(a.out!=0);put(r.startKey!=0);put(b.customerSequence.empty());
        put(len/10.);put(a.gap/len);put(a.gap==0);put(a.gap+1==int(len));
        put(a.delta/50);put(a.cost/50);put(m.dist/200);put(m.prev/50);put(m.next/50);
        put((m.waiting-before.waiting)/horizon);put(m.slack/horizon);put(before.slack/horizon);
        put((m.finish-before.finish)/horizon);put((c.dueDate-m.arrival)/horizon);
        put((m.arrival-c.readyTime)/horizon);put((k.startTime-s.currentTime)/horizon);
        put(m.room/cap);put(c.demand/cap);put((c.dueDate-c.readyTime)/horizon);
        put(a.out?client(a.out).demand/cap:0.);
        put(nxt/50);put((alt-nxt)/50);put(sl/horizon);put(std::log1p(count)/4);
        put(std::log1p(u.count)/5);put(u.tight>0);put(std::min(1.,u.mass));
        put(a.out?d.distances[d.index.at(a.in)][d.index.at(a.out)]/100.:0.);
    }
    // A patch is a pair of complete ordered routes from the previous plan or
    // pool. Keep the union of old customers fixed; insert exactly one request.
    // The only learned decision is which feasible patches to carry forward.
    void pairedActions(){
        memory();
        using Group=std::vector<Seq>;
        std::map<Seq,Group> bySet;
        auto key=[](Seq p){std::sort(p.begin(),p.end());return p;};
        for(auto& r:base)support.try_emplace(r.customerSequence);
        for(auto& [q,v]:support){
            Seq ids=key(q);
            if(std::adjacent_find(ids.begin(),ids.end())==ids.end())bySet[ids].push_back(q);
        }
        std::vector<Seq> sets;
        for(auto& r:base)sets.push_back(key(r.customerSequence));
        auto support3=[&](const Seq& q){
            auto& v=support.at(q);
            return std::array<double,3>{std::log1p(v.count)/5.,double(v.tight!=0),std::min(1.,v.mass)};
        };
        auto emit=[&](int i,const Seq& p,int j,const Seq& q){
            Edit b;
            int id=0;
            if(j>=0){
                b.index=j;b.route={base[j].startKey,q};
                if(!check(b.route,b.info))return;
                b.cost=b.delta=b.info.dist-original[j].dist;
                b.x[10]=static_cast<float>(b.info.dist/200.);
            }
            for(int k=0;k<=int(p.size());++k){
                Edit a;a.index=i;a.in=fresh;a.gap=k;
                a.route={base[i].startKey,p};
                a.route.customerSequence.insert(a.route.customerSequence.begin()+k,fresh);
                if(!check(a.route,a.info,fresh))continue;
                if(j>=0&&!id){
                    id=-1-int(other.size());
                    other[id].push_back(b);
                    ++stats.second;
                }
                a.out=id;
                auto& m=a.info;
                a.delta=m.dist-original[i].dist;a.cost=a.delta+b.delta;
                auto& c=client(fresh);
                auto& prior=base[i].customerSequence;
                int retained=0;for(int v:p)retained+=std::binary_search(sets[i].begin(),sets[i].end(),v);
                auto put=[&,r=0](double v)mutable{a.x[r++]=static_cast<float>(v);};
                put(j>=0);put(base[i].startKey>0);put(j>=0&&base[j].startKey>0);
                put(prior==p);put(p.size()/10.);put(q.size()/10.);
                put((prior.size()-retained)/10.);put((p.size()-retained)/10.);
                put(a.delta/50.);put(a.cost/50.);put(m.dist/200.);put(b.info.dist/200.);
                put(m.prev/50.);put(m.next/50.);put(m.slack/horizon);put(b.info.slack/horizon);
                put(m.room/cap);put(b.info.room/cap);
                put((c.dueDate-m.arrival)/horizon);put((m.arrival-c.readyTime)/horizon);
                put((m.waiting-original[i].waiting)/horizon);
                put(j>=0?(b.info.waiting-original[j].waiting)/horizon:0.);
                put((m.finish-original[i].finish)/horizon);
                put(j>=0?(b.info.finish-original[j].finish)/horizon:0.);
                put(k==0);put(k==int(p.size()));
                for(double v:support3(p))put(v);
                for(double v:support3(q))put(j>=0?v:0.);
                first.push_back(std::move(a));
            }
        };
        // Building a set index never changes the stored customer order.
        // Permuting the vehicle roles is necessary because only i receives x.
        for(int i=0;i<int(base.size());++i){
            for(auto& p:bySet.at(sets[i]))emit(i,p,-1,{});
            for(int j=0;j<int(base.size());++j){
                if(i==j)continue;
                Seq all=sets[i];all.insert(all.end(),sets[j].begin(),sets[j].end());
                std::sort(all.begin(),all.end());
                for(auto& [ids,left]:bySet){
                    if(ids==sets[i]||ids.size()>all.size()||
                       !std::includes(all.begin(),all.end(),ids.begin(),ids.end()))continue;
                    Seq rem;std::set_difference(all.begin(),all.end(),ids.begin(),ids.end(),std::back_inserter(rem));
                    auto it=bySet.find(rem);if(it==bySet.end())continue;
                    for(auto& p:left)for(auto& q:it->second)emit(i,p,j,q);
                }
            }
        }
        stats.first=int(first.size());
    }
    void generate(){
        if(paired){pairedActions();return;}
        const bool features=mode=="learn"||mode=="dump";
        if(features)memory();
        for(int i=0;i<int(base.size());++i){
            extend(i,fresh,0,first);
            if(mode=="insert")continue;
            for(int id:base[i].customerSequence){
                size_t prev=first.size();
                extend(i,fresh,id,first);
                if(first.size()==prev)continue;
                auto& receivers=other[id];
                for(int j=0;j<int(base.size());++j)if(j!=i)extend(j,id,0,receivers);
                if(receivers.empty()){first.resize(prev);other.erase(id);continue;}
                std::stable_sort(receivers.begin(),receivers.end(),[](auto& a,auto& b){return a.delta<b.delta;});
                stats.second+=int(receivers.size());
                for(auto& a:receivers)if(features)representation(a,nullptr);
                for(size_t j=prev;j<first.size();++j)first[j].cost+=receivers.front().delta;
            }
        }
        if(features)for(auto& a:first)representation(a,a.out?&other.at(a.out):nullptr);
        stats.first=int(first.size());
    }

    void rank(Actions& actions){
        if(mode=="learn")model.evaluate(actions);
        else for(auto& a:actions)a.score=-a.cost;
        std::stable_sort(actions.begin(),actions.end(),[](const Edit& a,const Edit& b){
            return a.score==b.score?a.cost<b.cost:a.score>b.score;
        });
    }
    Routes repair(){
        Routes columns;
        std::set<Key> unique;
        // Delta pricing: only the edited parts of each validated repair
        // reach the LP. The remaining original routes are still verified.
        if(changesOnly)for(auto& r:base)unique.emplace(r.startKey,r.customerSequence);
        std::set<int> ranked;
        rank(first);
        for(auto& a:first){
            if(stats.completed>=width)break;
            const Edit* receiver=nullptr;
            if(a.out){
                auto& next=other.at(a.out);
                if(!paired&&ranked.insert(a.out).second)rank(next);
                receiver=&next.front();
            }
            Routes proposal=base;
            proposal[a.index]=a.route;
            if(receiver)proposal[receiver->index]=receiver->route;
            std::erase_if(proposal,[](const StageRoute& r){return !r.startKey&&r.customerSequence.empty();});
            // The original witness validator checks the entire joint plan. No upper bound is set.
            auto witness=validateIntegerRoutes(s,BranchContext{},proposal);
            if(stats.cost<0||witness.routeCost<stats.cost)stats.cost=witness.routeCost;
            if(trace){
                plans<<s.stageId<<','<<a.out<<','<<witness.routeCost<<',';
                for(auto& r:proposal)plans<<r.startKey<<':'<<routeKey(r.customerSequence)<<'|';
                plans<<','<<a.score<<','<<(receiver?receiver->score:0.)<<'\n';
            }
            ++stats.completed;
            if(receiver)++stats.shifted;
            for(auto& r:proposal)if((initial||!r.customerSequence.empty())&&unique.emplace(r.startKey,r.customerSequence).second)
                columns.push_back(r);
        }
        stats.unique=int(columns.size());
        return columns;
    }
    void write(std::ofstream& dst,int i){
        auto emit=[&](int group,const Actions& acts){
            for(auto& a:acts){
                dst<<i<<' '<<group<<' '<<a.route.startKey<<' '<<a.out<<' '<<(a.route.customerSequence.empty()?std::string("-"):routeKey(a.route.customerSequence))
                   <<' '<<a.cost;
                for(auto x:a.x)dst<<' '<<x;
                dst<<'\n';
            }
        };
        emit(0,first);
        for(auto& [id,choices]:other)emit(id,choices);
    }
};

// Explicitly offline. This path sees only masked, disclosed states and cannot call solve().
int dump(){
    std::ifstream input(w.input);ensure(input.good(),"missing training pack");
    std::ofstream dst("actions.txt");dst.exceptions(std::ios::badbit|std::ios::failbit);
    dst<<std::setprecision(9);
    int cnt=0;
    while(true){
        StageProblem s;History h;double ref=-1.;
        if(!inputStage(input,s,h,ref))break;
        ensure(ref==-1.&&s.stageId>0,"unmasked training stage");
        std::vector<int> news;
        for(auto& c:s.customers)if(!h.seen.contains(c.id))news.push_back(c.id);
        ensure(news.size()==1,"expected one request");
        reset();StageData d(s);
        Engine e(d,h,news[0]);
        ensure(e.project(),"invalid projected training plan");
        e.generate();e.write(dst,cnt++);
    }
    ensure(cnt>0,"empty training states");return 0;
}
// Alternative placement of the same repair. No current dual exists yet.
// Admit the union of complete feasible plans, including external empty returns.
// If there is no complete cover, fall back to the solver's initial columns.
bool initialize(const StageData& d,DVRP_RmpController& rmp){
    if(!initial||mode.empty()||stats.calls||!d.stage.stageId||w.fresh.size()!=1)return false;
    ++stats.calls;
    auto t=Tick::now();
    Engine e(d,w.past,*w.fresh.begin());
    if(!e.project()){stats.fallback=1;w.z.build+=sec(t);return false;}
    e.generate();auto columns=e.repair();
    w.z.build+=sec(t);w.z.generatedH=columns.size();
    if(columns.empty()){stats.fallback=1;return false;}
    t=Tick::now();
    rmp.addRoutes(columns);
    stats.accepted=int(rmp.columns().size());
    ensure(stats.accepted==int(columns.size()),"incomplete start");
    w.z.addedH=stats.accepted;w.z.initialCols=stats.accepted;w.z.add+=sec(t);
    return true;
}
bool offer(const StageData& d,DVRP_RmpController& rmp,const RmpLpResult& lp){
    if(initial||mode.empty()||stats.calls||!d.stage.stageId||w.fresh.size()!=1)return false;
    ensure(root&&lp.phase==RmpPhase::Cost&&lp.duals&&!lp.softBoxActive&&!lp.relaxCapacity&&
        !lp.duals->heuristicOnly&&lp.duals->branches.empty()&&lp.duals->capacityDuals.empty()&&
        lp.duals->cutDuals.empty(),"repair outside raw root");
    ++stats.calls;
    auto& z=w.z;
    z.initialCols=rmp.columns().size();z.firstVal=*lp.objective;
    auto t=Tick::now();
    Engine e(d,w.past,*w.fresh.begin());
    if(!e.project()){stats.fallback=1;z.build+=sec(t);return false;}
    e.generate();
    Routes candidates=e.repair();
    z.build+=sec(t);z.generatedH=candidates.size();
    t=Tick::now();
    Routes send;std::set<Key> present;
    // The policy chooses the set of repairs. Equal sets must reach the LP
    // in the same order, even when the two rankings are different.
    std::sort(candidates.begin(),candidates.end(),[](const StageRoute& a,const StageRoute& b){
        return a.startKey==b.startKey?a.customerSequence<b.customerSequence:a.startKey<b.startKey;
    });
    for(auto& col:rmp.columns())present.emplace(col.route.startKey,col.route.customerSequence);
    const auto& y=*lp.duals;
    for(auto& r:candidates){
        if(present.contains(Key{r.startKey,r.customerSequence}))continue;
        auto rc=price(d,r,y);
        if(rc>=-tol)continue;
        send.push_back(r);
        if(trace){
            submitted<<d.stage.stageId<<','<<r.startKey<<','<<routeKey(r.customerSequence)<<','<<rc<<','
                     <<(r.startKey?y.externalStarts.at(r.startKey):0.)<<',';
            bool split=false;
            for(int id:r.customerSequence){if(split)submitted<<'|';submitted<<y.customers.at(id);split=true;}
            submitted<<'\n';
        }
    }
    if(!send.empty()){
        auto before=rmp.columns().size();rmp.addRoutes(send);
        stats.accepted=int(rmp.columns().size()-before);
        ensure(stats.accepted==int(send.size()),"unexpected repair admission count");
        z.addedH=stats.accepted;
    }
    z.add+=sec(t);
    return stats.accepted>0;
}
} // namespace Repair24
