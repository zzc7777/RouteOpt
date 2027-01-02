// Inserted in MemoryExperiment. Keys, templates and live prices never cross stages.
namespace Edit25 {
#include "policy25.inc"
thread_local Policy network;
thread_local std::string mode;
thread_local int fan,batch,passes,pick,strategy;
thread_local bool detail,live,quota,twin,releaseOne,familyDrop,eventFeatures,detectGap,gain;
thread_local int sets25;
thread_local int inLoop;
thread_local std::ofstream loopLog,loopPrice,alongside;
thread_local bool transfer25;
thread_local std::ofstream moveLog,movePriceLog;
thread_local std::string portfolio,cover,seed,join;
thread_local bool inheritOnly,scaled,immediate,coupled,children,deferred,compact,reserve,exhausted,trialBank,trialPlain,cycle,span,orthogonal,planDrop,nominated;
thread_local std::ofstream metrics,keptLog,offerLog,joinLog,skipLog,gainLog;
// Only a diagnostic checksum for comparing choices under two policies.
// The actual traces and solver witnesses are checked independently.
using ActionTag=unsigned long long;
void observeAction(ActionTag& tag,int round,const StageRoute& r) noexcept{
    auto push=[&](ActionTag x){tag=(tag^x)*1099511628211ULL;};
    push(round+1);push(r.startKey);push(r.customerSequence.size());
    for(int j:r.customerSequence)push(j);
}
struct State {
    ActionTag starterTag{},quoteTag{};
    std::vector<Edit> candidates;
    std::map<int,std::vector<unsigned char>> departures;
    bool installed{},basisReady{},samePlan{},warmPrimal{};
    int basisEdits{},setExamined{},setExtra{},setBetter{};
    std::size_t pivots{};
    std::vector<std::size_t> planBasis;
    int heurRounds{},boxRounds{},bundleOffers{},parallelCalls{};
    std::vector<unsigned char> offeredOnce;
    int groups{},dropped{},sentDrop{},calls{},parents{},variants{},kept{},net{},offered{},rows{},failed{},routes{},edges{},anchorCalls{};
    double infer{},insertCost=-1.,coverCost=-1.;
    int repriced{},later{},descendants{},completions{},anchor=-1,seedBase{},seedExtra{},familySize{},planSize{},altParent{},joined{},flipped{},bridge{};
    bool confirmed{},updated{},tried{},trimmed{};
    std::size_t prefix{};
    std::vector<unsigned char> served;
    int removed{},queries{},evaluated{},childOffers{},checked{},pending{},returned{};
    int omissions{},witnesses{},contests{},eligibleGain{};
    bool measured{};
    int childTried{},childReturns{},childZero{},derived{},visits{},inspected{},supplement{};
    double queryTime{};
};
thread_local State st;
void init(){
    mode=option("HP_EDIT25");if(mode.empty())return;
    ensure(option("HP_ARM10")=="A"&&w.configured=="record"&&
           (mode=="net"||mode=="rule"||mode=="export"),"isolated column edits");
    seed=option("HP_SEED25");
    cover=option("HP_COMPLETE25");
    strategy=std::stoi(option("HP_START25","0"));
    ensure(!strategy||(seed=="M"&&strategy>0&&strategy<=4),"start needs current plan");
    orthogonal=option("HP_SPAN25")=="2";
    span=option("HP_SPAN25")=="1"||orthogonal;
    nominated=option("HP_PLAN_DROP25")=="2";
    planDrop=option("HP_PLAN_DROP25")=="1"||nominated;
    ensure(!planDrop||(seed=="M"&&option("HP_DROP25").empty()),"plan neighbors require a repaired plan");
    ensure(!span||seed=="M","span without base");
    familyDrop=option("HP_DROP25")=="1";
    ensure(!familyDrop||seed=="M","single deletion without warm plan");
    ensure(seed.empty()||((seed=="B"||seed=="M")&&cover.empty()),"initial vs incumbent");
    ensure(cover.empty()||cover=="I"||cover=="K"||cover=="H","unsupported completion");
    portfolio=option("HP_ROWS25");
    ensure(portfolio.empty()||portfolio=="W"||portfolio=="U"||portfolio=="D","row scope");
    scaled=option("HP_UNITS25")=="1";
    eventFeatures=option("HP_EVENT25")=="1";
    ensure(!eventFeatures||option("HP_RELEASE25")!="1","conflicting feature slots");
    ensure(!scaled||mode!="export"||option("HP_SCORE_CHECK25")=="1","teacher needs physical cost");
    inheritOnly=option("HP_INHERIT25")=="1";
    ensure(!inheritOnly||mode=="rule","projection baseline only");
    releaseOne=option("HP_RELEASE25")=="1";
    live=option("HP_LIVE25")=="1";
    quota=option("HP_QUOTA25")=="1";
    twin=option("HP_TWIN25")=="1";
    fan=std::stoi(option("HP_FAN25","3"));
    batch=std::stoi(option("HP_BATCH25","4"));
    passes=std::stoi(option("HP_PASSES25","1"));
    ensure(!nominated||(!span&&batch>0),"incompatible nomination budget");
    ensure(fan>=0&&fan<=20&&batch>=0&&batch<=64&&passes>=1&&passes<=20,"budget");
    pick=std::stoi(option("HP_PICK25","0"));
    ensure(!pick||((pick==1||pick==2)&&batch&&twin&&!live&&!quota&&!inheritOnly&&!releaseOne&&
           !planDrop&&!familyDrop&&!span&&portfolio.empty()&&option("HP_LIBRARY25").empty()&&
           option("HP_JOIN25").empty()&&cover.empty()&&(seed.empty()||seed=="M")),
           "competing versions of one surviving order");
    gain=option("HP_GAIN25")=="1";
    ensure(!gain||(batch&&twin&&!live&&!quota&&!inheritOnly&&!releaseOne&&!pick&&
           !planDrop&&!familyDrop&&!span&&portfolio.empty()&&option("HP_LIBRARY25").empty()&&
           option("HP_JOIN25").empty()&&option("HP_LIFETIME25").empty()&&cover.empty()&&seed.empty()),
           "weighted repair pricing requires standard root edits");
    inLoop=std::stoi(option("HP_LOOP25","0"));
    ensure(!inLoop||((inLoop==1||inLoop==2)&&batch&&twin&&!fan&&!live&&!quota&&!releaseOne&&
           !planDrop&&!familyDrop&&!pick&&!span&&!gain&&!inheritOnly&&portfolio.empty()&&cover.empty()&&
           (seed.empty()||(seed=="M"&&passes>1))&&(strategy==0||strategy==2)&&
           (option("HP_HANDOFF25").empty()||(option("HP_HANDOFF25")=="O"&&seed=="M"&&strategy==2))&&
           option("HP_SETS25").empty()&&option("HP_MOVE25").empty()&&
           option("HP_LIFETIME25").empty()&&option("HP_LIBRARY25").empty()&&option("HP_JOIN25").empty()),
           "ordinary heuristic price context only");
    transfer25=option("HP_MOVE25")=="1";
    ensure(!transfer25||(batch&&passes>=2&&twin&&!fan&&!live&&!quota&&!releaseOne&&!planDrop&&
           !familyDrop&&!pick&&!span&&!gain&&!inheritOnly&&portfolio.empty()&&cover.empty()&&
           (seed.empty()||seed=="M")&&(strategy==0||strategy==2)&&option("HP_SETS25").empty()&&
           option("HP_LIFETIME25").empty()&&option("HP_LIBRARY25").empty()&&option("HP_JOIN25").empty()),
           "one additional stop requires ordinary ordered repairs");
    sets25=std::stoi(option("HP_SETS25","0"));
    ensure(sets25>=0&&sets25<=2&&(!(sets25==2)||strategy==2),"invalid cover basis");
    ensure(!sets25||(seed=="M"&&batch&&twin&&!fan&&!live&&!quota&&!releaseOne&&!planDrop&&
           !familyDrop&&!pick&&!span&&!gain&&portfolio.empty()&&(strategy==0||strategy==2)&&
           option("HP_LIBRARY25").empty()&&option("HP_JOIN25").empty()),
           "complete cover variant requires plain initial edits");
    auto sharing=option("HP_LIBRARY25");
    coupled=sharing=="C"||sharing=="G";
    children=sharing=="Z"||sharing=="G";
    ensure(sharing.empty()||((coupled||children)&&fan>0&&!releaseOne&&portfolio.empty()&&follow11==0),
           "closed library setup");
    deferred=option("HP_HANDOFF25")=="F";
    cycle=option("HP_HANDOFF25")=="R";
    immediate=option("HP_HANDOFF25")=="1"||cycle;
    ensure(!cycle||(passes>=2&&batch>0&&!fan&&cover.empty()&&!inheritOnly&&!releaseOne&&!live&&!quota&&
           portfolio.empty()&&(seed.empty()||seed=="M")&&option("HP_JOIN25").empty()),"repair cycle configuration");
    detectGap=option("HP_HANDOFF25")=="V"||option("HP_HANDOFF25")=="Vx";
    ensure(option("HP_HANDOFF25")!="Vx"||fan>0,"extension to preserve required");
    ensure(!detectGap||(twin&&!releaseOne&&!pick&&cover.empty()&&!familyDrop&&!planDrop&&!span),
           "single omission diagnostics require ordinary ordered edits");
    exhausted=option("HP_HANDOFF25")=="O"||detectGap;
    ensure(!exhausted||(batch>0&&portfolio.empty()&&option("HP_JOIN25").empty()&&sharing.empty()&&
           option("HP_LIFETIME25").empty()&&(seed.empty()||seed=="M")),
           "require full repair bank with ordinary singletons");
    ensure(!deferred||(batch&&passes>1),"deferred pricing setup");
    join=option("HP_JOIN25");
    ensure(join.empty()||((join=="J"||join=="Y"||join=="X")&&batch>0&&passes>=2&&
           !fan&&!releaseOne&&!inheritOnly&&!live&&!quota&&portfolio.empty()),"join setup");
    const auto life=option("HP_LIFETIME25");
    compact=life=="trim"||life=="relay";reserve=life=="reserve"||life=="relay"||life=="bank";
    trialBank=life=="bank";trialPlain=life=="plain";
    ensure(life.empty()||((compact||reserve||trialPlain)&&seed.empty()&&join.empty()&&(batch>0||trialPlain)&&!immediate&&!deferred),
           "edit bank configuration");
    if(mode=="export"){ensure(w.replay,"online teacher forbidden");return;}
    if(mode=="net")network.load(option("HP_MODEL25"));
    auto file=[](std::ofstream& out,const std::string& path,const std::string& header){
        out.open(path);out.exceptions(std::ios::failbit|std::ios::badbit);
        out<<std::setprecision(17)<<header<<'\n';
    };
    file(metrics,"edits25.csv","stage,mode,fan,batch,passes,calls,parents,variants,kept,offered,net,infer,routes,edges,anchor,failed,dropped,sent_drop,insert_cost,cover_cost,completed,best_edit,confirmed,updated,seed_base,seed_extra,joined,flipped,bridge,tried,children,repriced,later,chain_mode,trimmed,removed,queries,evaluated,child_offers,query_time,checked,pending,measured,returned,child_tried,child_returns,child_zero,derived,visits,inspected,supplement,span,family_size,plan_drop,plan_size,alt_parent,pick,groups,omissions,witnesses,gain,contests,eligible_gain,strategy,set_basis,basis_edits,basis_ready,same_plan,warm_primal,basis_pivots,sets,set_examined,set_extra,set_better,inline,inline_rounds,box_rounds,bundle_offers,parallel,starter_tag,quote_tag");
    detail=option("HP_TRACE25")=="1";
    if(detail){
        if(inLoop){
            file(loopLog,"inloop25.csv","stage,round,level,boxed,native,sent");
            file(loopPrice,"loopprices25.csv","stage,round,row,dual");
            file(alongside,"native25.csv","stage,round,start,seq");
        }
        if(transfer25){
            file(moveLog,"moved25.csv","stage,round,start,seq,rank,moved");
            file(movePriceLog,"moveprices25.csv","stage,round,row,dual");
        }
        if(gain)file(gainLog,"prices25.csv","stage,round,row,dual");
        file(keptLog,"variants25.csv","stage,mother,start,seq,cost,value,fresh,released");
        if(join=="X")file(skipLog,"skipped25.csv","stage,round,start,seq,rank");
        else if(!join.empty())file(joinLog,"joined25.csv","stage,round,start,seq,left,cut,right,suffix,reverse,via");
        file(offerLog,"offered25.csv","stage,round,start,seq,rc,vehicle,prices");
    }
}
void begin(){st=State{};if(!mode.empty())mask.reset();}
// Release transient data under this stage's timer, leaving the report
// counters, the neural policy and the next stage's actual history intact.
void finishStage() noexcept{
    if(mode.empty())return;
    decltype(st.candidates){}.swap(st.candidates);
    decltype(st.departures){}.swap(st.departures);
    decltype(st.planBasis){}.swap(st.planBasis);
    decltype(st.offeredOnce){}.swap(st.offeredOnce);
    decltype(st.served){}.swap(st.served);
    mask.reset();
    decltype(mask.edges){}.swap(mask.edges);
}
void report(const StageProblem& s){
    if(!metrics.is_open())return;
    ensure(!st.candidates.capacity()&&st.departures.empty()&&!st.planBasis.capacity()&&
           !st.offeredOnce.capacity()&&!st.served.capacity()&&!mask.edges.capacity(),
           "stage repair workspace was not released inside BP");
    if(s.stageId)w.z.method=w.configured;
    const auto& a=st;
    metrics<<s.stageId<<','<<mode<<','<<fan<<','<<batch<<','<<passes<<','<<a.calls<<','
           <<a.parents<<','<<a.variants<<','<<a.kept<<','<<a.offered<<','<<a.net<<','<<a.infer
           <<','<<a.routes<<','<<a.edges<<','<<a.anchorCalls<<','<<a.failed<<','<<a.dropped<<','<<a.sentDrop
           <<','<<a.insertCost<<','<<a.coverCost<<','<<a.completions<<','<<a.anchor<<','<<a.confirmed<<','<<a.updated<<','<<a.seedBase<<','<<a.seedExtra<<','<<a.joined<<','<<a.flipped<<','<<a.bridge<<','<<a.tried<<','<<a.descendants<<','<<a.repriced<<','<<a.later
           <<','<<(cover=="H")<<','<<a.trimmed<<','<<a.removed<<','<<a.queries<<','<<a.evaluated<<','<<a.childOffers<<','<<a.queryTime<<','<<a.checked<<','<<a.pending<<','<<a.measured<<','<<a.returned<<','<<a.childTried<<','<<a.childReturns<<','<<a.childZero<<','<<a.derived<<','<<a.visits<<','<<a.inspected<<','<<a.supplement<<','<<(orthogonal?2:int(span))<<','<<a.familySize<<','<<(nominated?2:int(planDrop))<<','<<a.planSize<<','<<a.altParent<<','<<pick<<','<<a.groups<<','<<a.omissions<<','<<a.witnesses<<','<<gain<<','<<a.contests<<','<<a.eligibleGain
           <<','<<strategy<<','<<a.installed<<','<<a.basisEdits<<','<<a.basisReady<<','<<a.samePlan<<','<<a.warmPrimal<<','<<a.pivots
           <<','<<sets25<<','<<a.setExamined<<','<<a.setExtra<<','<<a.setBetter
           <<','<<inLoop<<','<<a.heurRounds<<','<<a.boxRounds<<','<<a.bundleOffers<<','<<a.parallelCalls<<','<<a.starterTag<<','<<a.quoteTag<<'\n'<<std::flush;
}
PricingScope::PricingScope(bool resume){
    if(!resume||!children||mode.empty()||!st.routes)return;
    ensure(follow11==0,"unexpected concurrent graph controller");
    follow11=2;active=true;++st.descendants;
}
PricingScope::~PricingScope(){if(active)follow11=0;}
const unsigned char* source(int key,PricingLevel level){
    if(!key||(!root&&!(children&&follow11==2))||level==PricingLevel::Exact||st.departures.empty())return nullptr;
    auto it=st.departures.find(key);
    if(it==st.departures.end())return nullptr;
    ++st.anchorCalls;
    return it->second.data();
}
struct Mother {
    Seq q;
    int source{},id{-1},freq{},originalSize{};
    double rc=1e12,wt{};
    bool planned{};
};
struct Engine {
    const StageData& d;
    const StageProblem& s;
    const History& old;
    int fresh,n,L;
    std::map<int,const StartSpec*> starts;
    std::map<int,int> attached;
    std::vector<int> ids;
    std::vector<double> previous;
    std::vector<int> frequency,tight,plan;
    std::vector<Mother> templates;
    std::map<Key,int> distinct;
    double cap,horizon,unit=1.;
    Engine(const StageData& data,const History& h,int x):d(data),s(d.stage),old(h),fresh(x),n(d.n()),L(n+2),
         ids(L),previous(L),frequency(L*L),tight(L*L),plan(L*L),cap(std::max(1.,s.originStart.remainingCapacity)),
         horizon(std::max(1.,s.returnDepot.deadline-s.currentTime)){
        starts[0]=&s.originStart;
        for(auto& a:s.externalStarts){
            starts[a.startKey]=&a;attached[a.locationCustomerId]=a.startKey;
        }
        for(int j=1;j<=n;++j){
            if(scaled)unit=std::max(unit,d.sourceDistances.at(0)[j]/65.);
            int v=ids[j]=s.customers[j-1].id;
            auto it=old.dual.find(v);if(it!=old.dual.end())previous[j]=it->second;
        }
    }
    void project(){
        std::map<Seq,int> byOrder;
        auto visit=[&](const StageRoute& r,int p,bool chosen,double price,double weight){
            Seq q;int src=r.startKey;
            for(int id:r.customerSequence){
                auto it=d.index.find(id);
                if(it==d.index.end()){
                    if(q.empty()&&attached.contains(id))src=attached.at(id);
                    continue;
                }
                ensure(it->second!=fresh,"undeclared event in parent");
                if(std::find(q.begin(),q.end(),it->second)==q.end())q.push_back(it->second);
            }
            if(q.empty())return;
            for(int j=1;j<int(q.size());++j){
                int key=q[j-1]*L+q[j];++frequency[key];tight[key]+=price<=tol;plan[key]+=chosen;
            }
            auto [it,added]=byOrder.emplace(q,int(templates.size()));
            if(added){templates.emplace_back();templates.back().q=std::move(q);}
            auto& a=templates[it->second];++a.freq;
            if(a.id<0||chosen||weight>a.wt||(weight==a.wt&&price<a.rc)){
                a.source=src;a.id=p;a.originalSize=int(r.customerSequence.size());
            }
            a.planned|=chosen;a.rc=std::min(a.rc,price);a.wt=std::max(a.wt,weight);
        };
        for(int j=0;j<int(old.pool.size());++j)visit(old.pool[j],j,false,old.rc[j],old.weight[j]);
        for(int j=0;j<int(old.plan.size());++j)visit(old.plan[j],int(old.pool.size())+j,true,0.,1.);
        st.parents=int(templates.size());
    }
    // A backward pass computes the latest arrival at the first retained stop.
    // Reanchor on the inherited vehicle when possible, else use a feasible one.
    struct Option{ int start=-1,gap=-1; double dist=1.e30,room{},slack{}; };
    Option probe(const Seq& order,int preferred,int gap=-1,int omit=-1)const{
        double t=s.returnDepot.deadline,load=0,cost=0;int next=n+1;
        for(auto j=order.rbegin();j!=order.rend();++j){
            const auto& v=s.customers[*j-1];double leg=d.distances[*j][next];
            t=std::min(v.dueDate,t-leg-v.serviceTime);
            load+=v.demand;if(t<v.readyTime-1.e-8||load>cap+1.e-8)return {};
            cost+=leg;next=*j;
        }
        Option opt;double best=1.e30;
        for(auto& [k,a]:starts){
            if(k==omit)continue;
            double v=d.sourceDistances.at(k)[next];
            if(a->startTime+v>t+1.e-8||a->remainingCapacity+1.e-8<load)continue;
            if(k==preferred||v<best){
                opt={k,gap,cost+v,a->remainingCapacity-load,t-a->startTime-v};
                best=v;
                if(k==preferred)break;
            }
        }
        return opt;
    }
    void emit(const Mother& a,const Seq& q,const Option& z,double change,int removed=0){
        if(z.start<0||q.size()<2)return;
        StageRoute r;r.startKey=z.start;
        for(int j:q)r.customerSequence.push_back(ids[j]);
        auto [it,ok]=distinct.emplace(Key{r.startKey,r.customerSequence},int(st.candidates.size()));
        if(!ok)return;
        Edit b;b.released=ids.at(removed);b.r=std::move(r);b.parent=a.id;b.planned=a.planned;b.wt=a.wt;b.oldrc=a.rc;
        b.freq=a.freq;b.cost=z.dist;b.room=z.room;b.slack=z.slack;b.delta=change;
        b.same=z.start==a.source;b.fresh=z.gap>=0;
        const int len=int(q.size());
        auto& from=*starts.at(z.start);
        double t=from.startTime,sum=0,maxwait=0,oldsum=0,worst=1.e30,inherited=0,common=0,firm=0;
        double weighted=0,minFreq=1.e30,arrival=0,slack=1.e30,extra=0;
        int prev=0;
        for(int j:q){
            auto& v=s.customers[j-1];
            double arc=prev?d.distances[prev][j]:d.sourceDistances.at(z.start)[j];
            t+=arc;double wait=std::max(0.,v.readyTime-t);
            sum+=wait;maxwait=std::max(maxwait,wait);slack=std::min(slack,v.dueDate-t);
            if(prev&&j!=fresh&&prev!=fresh){
                int pos=prev*L+j;
                common+=std::log1p(frequency[pos]);firm+=tight[pos]>0;
                inherited+=plan[pos]>0;minFreq=std::min(minFreq,double(frequency[pos]));
            }
            if(j==fresh){arrival=t;extra+=arc;}
            if(prev==fresh)extra+=arc;
            oldsum+=previous[j];worst=std::min(worst,previous[j]-arc);
            t+=wait+v.serviceTime;prev=j;
        }
        const auto& x=s.customers[fresh-1];
        if(prev==fresh)extra+=d.distances[fresh][n+1];
        t+=d.distances[prev][n+1];
        double vol=std::max(1,len-1);
        b.prior=z.dist-oldsum;
        auto put=[&,j=0](double v)mutable{b.x[j++]=static_cast<float>(v);};
        put(a.planned);put(a.wt);put(a.rc<=tol);put(std::clamp(a.rc/unit,-50.,200.)/50);
        put(std::log1p(a.freq)/4);put(b.same);put(z.start!=0);put(b.fresh);
        put(len/10.);put((a.originalSize-int(a.q.size()))/10.);put(z.dist/unit/200);put(z.dist/unit/len/50.);
        put(change/unit/50);put(b.prior/unit/50.);put(oldsum/unit/200.);put(std::clamp(worst/unit,-100.,100.)/50.);
        put(inherited/vol);put(common/vol/5);put(firm/vol);put(minFreq>1.e20?0.:std::log1p(minFreq)/6.);
        put(z.room/cap);put(z.slack/horizon);put(waited(sum));put(maxwait/horizon);
        put((t-s.currentTime)/horizon);put(slack/horizon);put((from.startTime-s.currentTime)/horizon);
        put((s.currentTime-old.time)/horizon);put(b.fresh?double(z.gap)/len:0.);
        put(releaseOne?removed!=0:z.gap==0);put(releaseOne?previous[removed]/unit/50.:double(z.gap==len-1));put(b.fresh?(x.dueDate-arrival)/horizon:0.);
        put(extra/unit/80);put(x.demand/cap);put(n/60.);put(s.externalStarts.size()/12.);
        // Nonlearning control: reuse the previous relaxation price and actual
        // cost of each insertion. No future price or per-arc decision.
        b.value=float((-a.rc-change)/unit-2.*(z.start!=a.source)+.01*std::log1p(a.freq)+20.*a.wt);
        st.candidates.push_back(std::move(b));
    }
    double waited(double sum)const{return sum/horizon;}
    // One changed customer set. Keep the inherited order and vehicle.
    // Find the cheapest feasible slot in linear time via suffix deadlines.
    Option withEvent(const Seq& order,int k,std::vector<double>& latest)const{
        auto& start=*starts.at(k);
        const auto& x=s.customers[fresh-1];
        const int m=int(order.size());
        latest.resize(m+1);latest[m]=s.returnDepot.deadline;
        double load=x.demand;
        for(int i=m-1;i>=0;--i){
            auto& v=s.customers[order[i]-1];
            load+=v.demand;
            if(load>start.remainingCapacity+1.e-8)return {};
            int dest=i+1<m?order[i+1]:n+1;
            latest[i]=std::min(v.dueDate,latest[i+1]-v.serviceTime-d.distances[order[i]][dest]);
            if(latest[i]<v.readyTime-1.e-8)return {};
        }
        double t=start.startTime,best=1.e30;
        int gap=-1;
        auto& src=d.sourceDistances.at(k);
        for(int i=0;i<=m;++i){
            const int v=i<m?order[i]:n+1;
            const auto& leg=i?d.distances[order[i-1]]:src;
            double at=std::max(x.readyTime,t+leg[fresh]);
            double extra=leg[fresh]+d.distances[fresh][v]-leg[v];
            if(extra<best&&at<=x.dueDate+1.e-8&&at+x.serviceTime+d.distances[fresh][v]<=latest[i]+1.e-8){
                best=extra;gap=i;
            }
            if(i<m){
                auto& a=s.customers[v-1];
                t=std::max(t+leg[v],a.readyTime)+a.serviceTime;
            }
        }
        if(gap<0)return {};
        Seq extended=order;extended.insert(extended.begin()+gap,fresh);
        auto z=probe(extended,k,gap);
        ensure(z.start==k,"insertion window mismatch");
        return z;
    }
    void release(const Mother& a,Seq q,const Option& z){
        std::vector<double> latest;
        for(int j=0;j<int(q.size());++j){
            int out=q[j];q.erase(q.begin()+j);
            auto ins=withEvent(q,z.start,latest);
            if(ins.start>=0){
                q.insert(q.begin()+ins.gap,fresh);
                // Holding the same old dual, a removed customer's value is lost.
                emit(a,q,ins,ins.dist-z.dist+previous[out],out);
                q.erase(q.begin()+ins.gap);
            }
            q.insert(q.begin()+j,out);
        }
    }
    void relativeToPlan();
    void generate(){
        project();
        std::vector<std::pair<int,Option>> choices;
        for(auto& a:templates){
            Seq q=a.q;
            // A changed start can make the front of the route infeasible.
            // Trim the shortest prefix necessary to recover a feasible suffix.
            Option z=probe(q,a.source);
            while(z.start<0&&q.size()>1){
                q.erase(q.begin());z=probe(q,a.source);
            }
            if(z.start<0)continue;
            if(releaseOne&&q.size()>=2)choices.emplace_back(int(&a-templates.data()),z);
            emit(a,q,z,0.);
            if(inheritOnly)continue;
            if(twin&&starts.size()>1&&q.size()>1){
                auto other=probe(q,-1,-1,z.start);
                if(other.start>=0)emit(a,q,other,other.dist-z.dist);
            }
            Option ins;
            for(int i=0;i<=int(q.size());++i){
                q.insert(q.begin()+i,fresh);
                auto v=probe(q,a.source,i);
                if(v.start>=0&&v.dist<ins.dist)ins=v;
                q.erase(q.begin()+i);
            }
            if(ins.start>=0){
                q.insert(q.begin()+ins.gap,fresh);emit(a,q,ins,ins.dist-z.dist);
                if(twin&&starts.size()>1){
                    auto other=probe(q,-1,ins.gap,ins.start);
                    if(other.start>=0)emit(a,q,other,other.dist-z.dist);
                }
            }
        }
        // Baseline repairs take precedence if an equivalent ordered child
        // already exists. Only then enumerate additional coverage patterns.
        for(auto [i,z]:choices){
            auto& a=templates[i];
            Seq q=a.q;
            while(q.size()>1&&probe(q,a.source).start<0)q.erase(q.begin());
            release(a,q,z);
        }
        st.variants=int(st.candidates.size());
        if(eventFeatures&&mode!="rule"&&!st.candidates.empty())relativeToPlan();
    }

    // Prefixes and suffixes can meet at a common retained customer. Each
    // transition must be witnessed by a complete, feasible, selected edit.
    void activate(){
        auto& lib=st.candidates;
        if(lib.empty())return;
        if(pick||(mode=="net"&&network.choice)){
            auto t=Tick::now();st.groups=Policy::families(lib,ids.at(fresh));
            if(mode=="net"&&network.choice&&!pick)st.infer+=sec(t);
        }
        if(mode=="net"){
            auto t=Tick::now();network.predict(lib,st.groups);st.infer+=sec(t);++st.net;
        }
        std::sort(lib.begin(),lib.end(),[](const Edit& a,const Edit& b){
            if(a.value!=b.value)return a.value>b.value;
            return std::tie(a.r.startKey,a.r.customerSequence)<std::tie(b.r.startKey,b.r.customerSequence);
        });
        if(pick==2){
            // Fixed representative ablation. Only our extra heuristic sees
            // this shortened list. The exact solver is unchanged.
            std::vector<unsigned char> chosen(st.groups);
            std::erase_if(lib,[&](const Edit& b){
                if(chosen.at(b.family))return true;
                chosen[b.family]=1;return false;
            });
        }
        if(releaseOne){
            // The learned KEEP vs release decision is local to a real parent.
            // Retain at most one child carrying the new event for each parent.
            std::vector<int> kept(old.pool.size()+old.plan.size());
            std::erase_if(lib,[&](const Edit& b){return b.fresh&&kept.at(b.parent)++;});
            // Eliminate duplicates before counting retained edits.
        }
        // Each covered customer and each used external vehicle nominates
        // its top h *complete routes*. With U the very same union supplies
        // the master and describes all permitted historical overlaps.
        std::vector<unsigned char> nominate;
        if(!portfolio.empty()){
            ensure(fan>0,"missing row budget");
            std::map<int,int> have;
            for(auto& b:lib){
                bool take=false;
                if(b.r.startKey)take=have[-b.r.startKey]++<fan;
                for(int j:b.r.customerSequence)if(have[j]++<fan)take=true;
                nominate.push_back(take);
            }
            if(portfolio=="U"||portfolio=="D"){
                int at=0;
                std::erase_if(lib,[&](const Edit&){return !nominate.at(at++);});
                nominate.clear();
            }
        }
        auto finish=[&]{
            st.dropped=0;for(auto& b:lib)st.dropped+=b.released!=0;
            st.kept=int(lib.size());
            if(detail)for(auto& b:lib)
                keptLog<<s.stageId<<','<<b.parent<<','<<b.r.startKey<<','<<routeKey(b.r.customerSequence)
                       <<','<<b.cost<<','<<b.value<<','<<b.fresh<<','<<b.released<<'\n';
        };
        if(!fan||portfolio=="D"){finish();return;}
        std::vector<unsigned char> selected;
        if(coupled)selected.resize(lib.size());
        mask.reset();mask.stage=s.stageId;mask.n=n;mask.heavy=true;
        mask.edges.assign(L*L,0);
        for(int t=0;t<L;++t){mask.edges[t]=1;mask.edges[t*L+n+1]=1;}
        std::vector<int> degree(L);
        std::vector<unsigned char> activeOrder(pick==1?st.groups:0);
        std::map<int,int> dep;
        for(auto& a:s.externalStarts){
            auto& out=st.departures[a.startKey];out.assign(L,0);out[n+1]=1;
        }
        for(auto& b:lib){
            if(pick==1&&activeOrder.at(b.family))continue;
            if(!nominate.empty()&&!nominate.at(&b-lib.data()))continue;
            auto& r=b.r;
            int k=r.startKey,first=d.index.at(r.customerSequence.front());
            if(portfolio.empty()&&k&&!st.departures.at(k)[first]&&dep[k]>=fan)continue;
            bool accept=true;
            int u=0;
            for(int v:r.customerSequence){
                int j=d.index.at(v);
                if(portfolio.empty()&&u&&!mask.edges[u*L+j]&&degree[u]>=fan){accept=false;break;}
                u=j;
            }
            if(!accept)continue;
            if(pick==1)activeOrder[b.family]=1;
            if(k&&!st.departures.at(k)[first]){++dep[k];st.departures.at(k)[first]=1;}
            u=0;
            for(int v:r.customerSequence){
                int j=d.index.at(v);
                if(u&&!mask.edges[u*L+j]){mask.edges[u*L+j]=1;++degree[u];++st.edges;}
                u=j;
            }
            if(coupled)selected[&b-lib.data()]=1;
            ++st.routes;
        }
        if(coupled){
            int j=0;
            std::erase_if(lib,[&](const Edit&){return !selected.at(j++);});
            ensure(int(lib.size())==st.routes,"direct pricing and extension disagree");
        }
        finish();
        w.z.active=st.edges;
        // When a vehicle has no retained column leave its start unconstrained.
        for(auto& a:s.externalStarts)if(!dep[a.startKey])st.departures.erase(a.startKey);
    }
};
#include "join25.inc"
#include "transfer25.inc"
// Reconstruct an integer witness from the same history. Physical customer
// identifiers only. The receiver verifies all coverage equations, resources,
// costs and start identities again before ANY upper bound can be published.
struct Completion {
    const StageData& d;
    int fresh;
    Routes base;
    double distance(const StageRoute& r)const{
        int last=0;double c=0;
        for(int id:r.customerSequence){
            int j=d.index.at(id);
            c+=last?d.distances[last][j]:d.sourceDistances.at(r.startKey)[j];
            last=j;
        }
        return c+(last?d.distances[last][d.n()+1]:d.sourceDistances.at(r.startKey)[d.n()+1]);
    }
    bool project(const History& history=w.past){
        std::map<int,int> at;
        std::set<int> starts,seen;
        for(auto& k:d.stage.externalStarts)
            if(!at.emplace(k.locationCustomerId,k.startKey).second)return false;
        for(auto& r:history.plan){
            auto& q=r.customerSequence;
            auto i=std::find_if(q.begin(),q.end(),[&](int id){return d.index.contains(id);});
            if(i==q.end())continue;
            int k=r.startKey;
            if(i!=q.begin()){
                if(!at.contains(*(i-1)))return false;
                k=at.at(*(i-1));
            }
            if(k&&(!d.sourceDistances.contains(k)||!starts.insert(k).second))return false;
            for(auto j=i;j!=q.end();++j)
                if(*j==fresh||!d.index.contains(*j)||!seen.insert(*j).second)return false;
            base.push_back({k,Seq(i,q.end())});
        }
        if(seen.size()+1!=d.stage.customers.size())return false;
        for(auto& v:d.stage.externalStarts)if(!starts.contains(v.startKey))base.push_back({v.startKey,{}});
        return std::all_of(base.begin(),base.end(),[&](auto& r){return validTrial(d,r);});
    }
    // Cheapest feasible insertion, including an additional depot vehicle.
    bool insert(Routes& work,int id)const{
        int row=-1,gap=-1;
        double best=1.e30;
        for(int i=0;i<int(work.size());++i){
            auto& r=work[i];auto& q=r.customerSequence;
            const auto initial=distance(r);
            for(int j=0;j<=int(q.size());++j){
                q.insert(q.begin()+j,id);
                auto gain=distance(r)-initial;
                if(gain<best-1.e-8&&validTrial(d,r)){best=gain;row=i;gap=j;}
                q.erase(q.begin()+j);
            }
        }
        StageRoute single{0,{id}};
        if(distance(single)<best-1.e-8&&validTrial(d,single)){
            work.push_back(std::move(single));return true;
        }
        if(row<0)return false;
        auto& q=work[row].customerSequence;q.insert(q.begin()+gap,id);
        return true;
    }
    void examine(Routes& work,Routes& proposal,int serial)const{
        double best=0.;
        for(auto& r:work){
            if(!validTrial(d,r))return;
            best+=distance(r);
        }
        if(!serial)st.insertCost=best;
        else ++st.completions;
        if(st.coverCost<0||best<st.coverCost-1.e-8){
            st.coverCost=best;st.anchor=serial;proposal=std::move(work);
        }
    }
#include "chain25.inc"
    void complete(const Routes& sent,Routes& proposal){
        if(cover=="H")chain(sent,proposal);
        else repair(sent,proposal);
        if(detail&&!proposal.empty()){
            std::ofstream trace("witness25.txt");
            trace.exceptions(std::ios::failbit|std::ios::badbit);
            for(auto& r:proposal){
                trace<<r.startKey;
                for(int id:r.customerSequence)trace<<' '<<id;
                trace<<'\n';
            }
        }
    }
    void repair(const Routes& sent,Routes& proposal){
        if(!project())return;
        Routes original=base;
        if(insert(original,fresh))examine(original,proposal,0);
        if(cover!="K")return;
        // Pin a real first-round negative column carrying the event.
        // Keep each unaffected suffix in order. An occupied external start
        // cannot be used twice, so reinsert its displaced customers.
        std::vector<unsigned char> in(d.n()+1);
        int serial=0;
        for(auto& column:sent){
            ++serial;
            auto& q=column.customerSequence;
            if(std::find(q.begin(),q.end(),fresh)==q.end())continue;
            std::fill(in.begin(),in.end(),0);
            for(int j:q)in[d.index.at(j)]=1;
            Routes work;Seq displaced;
            for(auto& r:base){
                Seq left;
                for(int j:r.customerSequence)if(!in[d.index.at(j)])left.push_back(j);
                if(r.startKey&&r.startKey==column.startKey)displaced=std::move(left);
                else if(r.startKey||!left.empty())work.push_back({r.startKey,std::move(left)});
            }
            bool ok=true;
            for(int j:displaced)if(!insert(work,j)){ok=false;break;}
            if(!ok)continue;
            work.push_back(column);examine(work,proposal,serial);
        }
    }
};
// An estimate from the previous prices, relative to a feasible completion
// of the *previous dispatch*. This is a ranking signal only. In particular
// it is NEVER substituted for current duals or used to skip verification.
void Engine::relativeToPlan(){
    const int x=ids.at(fresh);
    Completion p{d,x};
    const bool ok=p.project(old);
    double before=0.;
    if(ok)for(const auto& r:p.base)before+=p.distance(r);
    const bool have=ok&&p.insert(p.base,x);
    double total=0.;
    if(have)for(const auto& r:p.base)total+=p.distance(r);
    const double delta=have?total-before:0.;
    std::map<int,double> vehicle;
    if(have)for(const auto& r:p.base){
        if(!r.startKey)continue;
        double left=p.distance(r);
        for(int id:r.customerSequence)left-=id==x?delta:previous[d.index.at(id)];
        vehicle[r.startKey]=left;
    }
    const double scale=std::max(1.,total/n);
    double peak=0.;
    std::vector<double> best(n+1,-1.e30);
    for(auto& b:st.candidates){
        b.raw=(b.fresh?delta:0.)-b.prior+(b.r.startKey?vehicle[b.r.startKey]:0.);
        peak=std::max(peak,b.raw);
        for(int id:b.r.customerSequence){
            auto& v=best[d.index.at(id)];v=std::max(v,b.raw);
        }
    }
    for(auto& b:st.candidates){
        auto relative=[&](double t){return float(std::clamp(t/scale,-12.,12.));};
        double diff=0.,largest=0.;int leads=0;
        for(int id:b.r.customerSequence){
            const auto gap=best[d.index.at(id)]-b.raw;
            diff+=gap;largest=std::max(largest,gap);
            leads+=gap<=tol;
        }
        const int len=int(b.r.customerSequence.size());
        b.x[14]=relative(delta);
        b.x[19]=relative(peak);
        b.x[22]=relative(b.raw);
        b.x[23]=relative(diff/len);
        b.x[29]=float(leads)/len;
        b.x[30]=relative(largest);
        b.x[32]=float(have);
    }
}
#include "subsequence25.inc"
#include "span25.inc"
// Before any new-stage dual exists, construct a feasible restricted master
// from the previous plan + ranked whole-route edits. Never count these as
// negative columns. If projection fails the ordinary initialization is used.
// Transform a full feasible repair P around one ranked edit containing the
// new request. A touched old route retains its other customers in order.
// If its vehicle has been taken, only its uncommitted suffix may switch to
// an idle depot vehicle. All current obligations stay at their actual starts.
// Retain the entire alternative cover within a common initial-column budget.
// The ordinary initial master already represents singleton and empty returns.
void coverSeeds25(const StageData& d,Routes& starter,Routes& residual,
                  std::set<Key>& seen,int limit,Routes& bestPlan){
    const int x=*w.fresh.begin();
    const int base=st.seedBase;
    Completion checks{d,x};
    double ref=0.;
    for(int i=0;i<base;++i)ref+=checks.distance(starter[i]);
    double best=ref;
    std::vector<unsigned char> taken(d.n()+1);
    for(const auto& candidate:st.candidates){
        if(st.seedExtra+int(residual.size())>=limit)break;
        if(!candidate.fresh)continue;
        const auto& r=candidate.r;
        if(seen.contains(Key{r.startKey,r.customerSequence}))continue;
        ++st.setExamined;
        std::fill(taken.begin(),taken.end(),0);
        for(int id:r.customerSequence)taken[d.index.at(id)]=1;
        ensure(taken[d.index.at(x)]&&validTrial(d,r),"invalid incoming edit");
        Routes needed,alternative;
        double cost=checks.distance(r);
        bool feasible=true;
        for(int i=0;i<base;++i){
            const auto& src=starter[i];
            StageRoute q{src.startKey,{}};
            if(r.startKey&&r.startKey==q.startKey)q.startKey=0;
            for(int id:src.customerSequence)
                if(!taken[d.index.at(id)])q.customerSequence.push_back(id);
            if(!q.startKey&&q.customerSequence.empty())continue;
            if(!validTrial(d,q)){feasible=false;break;}
            cost+=checks.distance(q);
            if(sets25==2)alternative.push_back(q);
            if(q.customerSequence.size()>=2&&!seen.contains(Key{q.startKey,q.customerSequence}))
                needed.push_back(std::move(q));
        }
        if(!feasible)continue;
        if(st.seedExtra+int(residual.size())+1+int(needed.size())>limit)continue;
        st.setBetter+=cost<ref-1.e-8;
        if(sets25==2&&cost<best-1.e-8){
            best=cost;
            bestPlan.clear();
            bestPlan.push_back(r);
            for(auto& q:alternative)bestPlan.push_back(std::move(q));
        }
        starter.push_back(r);
        ensure(seen.emplace(r.startKey,r.customerSequence).second,"repeated anchor");
        ++st.seedExtra;
        for(auto& q:needed){
            ensure(seen.emplace(q.startKey,q.customerSequence).second,"overlapping leftovers");
            residual.push_back(std::move(q));
        }
    }
    st.setExtra=int(residual.size());
}
bool readyToStart25(const RmpLpResult& lp,bool scheduled){
    ensure(strategy&&st.seedBase&&!st.basisReady&&lp.phase==RmpPhase::Feasibility,
           "duplicate warm start");
    st.basisReady=true;
    st.pivots=lp.dataStatistics.simplexIterations;
    if(st.installed){
        // Only a diagnostic. Never transfer a feasibility or cost result.
        st.samePlan=true;
        for(auto id:st.planBasis)if(std::abs(lp.lambda.at(id)-1.)>1.e-6)st.samePlan=false;
    }
    st.warmPrimal=scheduled&&strategy!=3;
    return st.warmPrimal;
}
bool initialize(const StageData& d,DVRP_RmpController& rmp,bool clear,bool& warm){
    if(mode.empty()||seed.empty()||st.calls||!d.stage.stageId||w.fresh.size()!=1||
       w.past.pool.empty()||d.n()<2)return false;
    ensure(rmp.columns().empty()&&root,"master must be empty and at root");
    const int x=*w.fresh.begin();
    auto t=Tick::now();
    Completion repair{d,x};
    if(!repair.project()||!repair.insert(repair.base,x)){
        w.z.build+=sec(t);return false;
    }
    auto& starter=repair.base;
    std::set<Key> seen;
    for(auto& r:starter){
        ensure(validTrial(d,r),"invalid projected startup");
        ensure(seen.emplace(r.startKey,r.customerSequence).second,"duplicate projected route");
    }
    st.seedBase=int(starter.size());
    // P repairs the actual dispatch. A deletion is a competing multi-stop
    // column, never a replacement plan. Recheck even when demand fell:
    // truncated travel times are not necessarily metric.
    Routes neighbors,bestPlan;
    if(planDrop&&!nominated){
        for(const auto& r:starter){
            if(r.customerSequence.size()<3)continue;
            for(int i=0;i<int(r.customerSequence.size());++i){
                auto child=r;
                child.customerSequence.erase(child.customerSequence.begin()+i);
                if(validTrial(d,child)&&seen.emplace(child.startKey,child.customerSequence).second)
                    neighbors.push_back(std::move(child));
            }
        }
        if(batch && int(neighbors.size())>std::min(160,batch*d.n()+4))
            neighbors.resize(std::min(160,batch*d.n()+4));
        st.planSize=int(neighbors.size());
        ensure(st.planSize<=d.n(),"too many plan deletions");
    }
    if(batch||fan||mode=="net"){
        Engine e(d,w.past,d.index.at(x));e.generate();e.activate();
    }
    if(nominated){
        // Nominate at most one feasible alternative for each stop from
        // the ranked parent routes. Mothers already in P remain eligible.
        // The child competes with direct edits for the SAME budget.
        const int cap=std::min({d.n(),160,batch*d.n()+4});
        std::vector<unsigned char> used(d.n()+1);
        const auto base=seen;
        for(const auto& b:st.candidates){
            if(int(neighbors.size())>=cap)break;
            const auto& r=b.r;
            const auto& seq=r.customerSequence;
            if(seq.size()<3)continue;
            for(int i=0;i<int(seq.size())&&int(neighbors.size())<cap;++i){
                const int customer=d.index.at(seq[i]);
                if(used[customer])continue;
                auto child=r;
                child.customerSequence.erase(child.customerSequence.begin()+i);
                if(!validTrial(d,child)||!seen.emplace(child.startKey,child.customerSequence).second)continue;
                neighbors.push_back(std::move(child));
                used[customer]=1;
                st.altParent+=!base.contains({r.startKey,seq});
            }
        }
        st.planSize=int(neighbors.size());
    }
    w.z.generatedH=st.kept;
    if(batch && st.planSize<std::min(160,batch*d.n()+4)){
        int limit=std::min(160,batch*d.n()+4)-st.planSize;
        if(sets25)coverSeeds25(d,starter,neighbors,seen,limit,bestPlan);
        else if(span){
            const auto chosen=orthogonal?independent25(d,starter,limit,seen):span25(d,starter,limit,seen);
            for(int rank:chosen){
                const auto& r=st.candidates[rank].r;
                ensure(validTrial(d,r)&&seen.emplace(r.startKey,r.customerSequence).second,"invalid joint edit");
                starter.push_back(r);++st.seedExtra;
            }
        }else{
            std::vector<unsigned char> taken(pick==1?st.groups:0);
            for(auto& b:st.candidates){
                if(pick==1&&taken.at(b.family))continue;
                auto& r=b.r;
                if(seen.emplace(r.startKey,r.customerSequence).second){
                    ensure(validTrial(d,r),"invalid initial column edit");
                    if(pick==1)taken[b.family]=1;
                    starter.push_back(r);
                    if(++st.seedExtra>=limit)break;
                }
            }
        }
    }
    // Fixed-budget counterfactuals. The lowest-ranked tail gives up one
    // slot for each additional distinct old-customer deletion. Every mother
    // survives the swap. Do not displace an already selected direct edit.
    if(familyDrop && st.seedExtra){
        const int reserve=std::min(st.seedExtra/2,d.n()-1);
        const int total=st.seedBase+st.seedExtra;
        std::set<int> released;
        Routes complement;
        for(int j=st.seedBase;j<total-reserve&&int(complement.size())<reserve;++j){
            const auto& mother=starter.at(j);
            const auto& q=mother.customerSequence;
            if(q.size()<=2)continue;
            for(int k=0;k<int(q.size())&&int(complement.size())<reserve;++k){
                if(q[k]==x||released.contains(q[k]))continue;
                auto child=mother;
                child.customerSequence.erase(child.customerSequence.begin()+k);
                if(!validTrial(d,child)||!seen.emplace(child.startKey,child.customerSequence).second)continue;
                released.emplace(q[k]);
                complement.push_back(std::move(child));
            }
        }
        st.familySize=int(complement.size());
        st.seedExtra-=st.familySize;
        starter.resize(total-st.familySize);
        for(auto& r:complement)starter.push_back(std::move(r));
    }
    for(auto& r:neighbors)starter.push_back(std::move(r));
    if(detail){
        std::ofstream log("initial25.txt");
        log.exceptions(std::ios::failbit|std::ios::badbit);
        for(auto& r:starter){
            log<<r.startKey;
            for(int id:r.customerSequence)log<<' '<<id;
            log<<'\n';
        }
    }
    Routes priority;
    const auto active=bestPlan.empty()?std::size_t(st.seedBase):bestPlan.size();
    if(clear&&strategy>1)priority=bestPlan.empty()?starter:bestPlan; // before canonical LP ordering
    std::sort(starter.begin(),starter.end(),[](auto& a,auto& b){
        return std::tie(a.startKey,a.customerSequence)<std::tie(b.startKey,b.customerSequence);
    });
    w.z.build+=sec(t);
    t=Tick::now();
    for(const auto& q:starter)observeAction(st.starterTag,0,q);
    rmp.addRoutes(starter);
    ensure(rmp.columns().size()==starter.size(),"incomplete startup");
    if(seed=="M")rmp.addInitialRoutes(true);
    if(clear&&strategy){
        warm=strategy==1; // same first-cost method without an installed basis
        if(strategy>1){
            auto ids=rmp.startFromPlan25(priority,active,strategy>=3);
            st.installed=warm=!ids.empty();
            if(warm){
                st.planBasis.assign(ids.begin(),ids.begin()+active);
                for(std::size_t j=active;j<ids.size();++j){
                    const auto& r=rmp.columns().at(ids[j]).route;
                    st.basisEdits+=r.customerSequence.size()>1;
                }
                if(detail){
                    std::ofstream log("basis25.txt");
                    log.exceptions(std::ios::failbit|std::ios::badbit);
                    for(auto id:ids){
                        const auto& r=rmp.columns().at(id).route;
                        log<<r.startKey;
                        for(int c:r.customerSequence)log<<' '<<c;
                        log<<'\n';
                    }
                }
            }
        }
    }
    w.z.initialCols=rmp.columns().size();w.z.add+=sec(t);
    st.calls=1;
    return true;
}
#include "inloop25.inc"
// Does the true current LP still expose an improving member of the
// inherited repair set? Only the full price oracle can certify global
// closure. An unsuccessful full check goes back to the normal scheduler.
bool fallback(const StageData& d,const DVRP_RmpController& rmp,const RmpLpResult& lp){
    if(mode.empty()||st.witnesses||(!immediate&&!exhausted)||!st.calls||w.past.pool.empty())return false;
    // With ordinary heuristic pricing, check only the very first
    // unperturbed optimum of the seeded master. Later calls use the native
    // schedule even if prices subsequently change the library's status.
    if(inLoop && (st.calls!=1||st.checked||!st.seedExtra))return false;
    if(cycle){
        // At most one full price per completed repair round and only after
        // a real inherited edit. No activation on a cold master.
        if((!st.seedExtra&&!st.offered)||st.inspected>=st.calls)return false;
    }else if(st.tried)return false;
    if(exhausted){
        // No warm decision without a real edited column entering the RMP.
        if(!st.offered&&!st.seedExtra)return false;
        ensure(root&&lp.duals&&!lp.softBoxActive&&!lp.duals->heuristicOnly&&
               !lp.relaxCapacity&&lp.duals->branches.empty()&&lp.duals->cutDuals.empty()&&
               lp.duals->capacityDuals.empty(),"wrong repair library prices");
        const auto t=Tick::now();
        const bool open=std::any_of(st.candidates.begin(),st.candidates.end(),
            [&](const Edit& a){return price(d,a.r,*lp.duals)<-tol;});
        w.z.add+=sec(t);
        ++st.checked;
        if(open){++st.pending;return false;}
        if(detectGap){
            // The LP can still expose a profitable detour outside the
            // repaired orders. Here we only inspect, never add the detour
            // or certify anything. Return control to unmasked pricing if
            // such a direction exists. Empty evidence permits one full
            // pricing query, exactly as in the exhaustion-only control.
            const auto start=Tick::now();
            const auto gap=omissionOffers(d,rmp,lp,nullptr);
            st.omissions=gap.omissions;
            st.witnesses=gap.negative;
            // Vx cancels the early call alone, leaving the same candidate
            // extensions active as when the diagnostic was disabled.
            if(st.witnesses&&option("HP_HANDOFF25")!="Vx"){
                mask.reset();
                st.departures.clear();
            }
            w.z.add+=sec(start);
            if(st.witnesses)return false;
        }
    }
    st.inspected=st.calls;++st.visits;st.tried=true;
    return true;
}
void measured(std::size_t count){
    ensure(st.tried&&(!st.measured||cycle)&&root,"unexpected early validation");
    if(!st.measured)st.returned=int(count);
    else st.supplement+=int(count);
    st.measured=true;
}
void accepted(double validated,bool better){
    ensure(st.coverCost>=0&&std::abs(st.coverCost-validated)<=1.e-5,"mismatched plan value");
    st.confirmed=true;st.updated=better;
}
bool offer(const StageData& d,DVRP_RmpController& rmp,const RmpLpResult& lp,Routes& proposal,bool late){
    if(inLoop)return false;
    if(late?(!deferred||!st.calls):(deferred&&st.calls))return false;
    if(mode.empty()||!d.stage.stageId||w.fresh.size()!=1||w.past.pool.empty()||st.witnesses||(st.tried&&!cycle)||st.calls>=passes||
       (!seed.empty()&&!st.seedBase))return false;
    ensure(root&&lp.duals&&!lp.duals->heuristicOnly&&!lp.relaxCapacity&&lp.duals->branches.empty()&&
           lp.duals->cutDuals.empty()&&lp.duals->capacityDuals.empty(),"not current root");
    auto& z=w.z;
    if(!st.calls){
        auto t=Tick::now();
        z.initialCols=rmp.columns().size();z.firstVal=*lp.objective;
        if(batch||fan||mode=="net"){
            Engine e(d,w.past,d.index.at(*w.fresh.begin()));e.generate();e.activate();
        }
        if(reserve)st.served.assign(st.candidates.size(),0);
        st.prefix=rmp.columns().size();
        z.generatedH=st.kept;z.build+=sec(t);
    }
    ++st.calls;
    if(late)++st.repriced;
    z.lastVal=*lp.objective;
    if(!batch||st.candidates.empty()){
        if(!cover.empty()&&st.calls==1){
            auto t=Tick::now();
            Completion{d,*w.fresh.begin()}.complete({},proposal);
            z.build+=sec(t);
        }
        return false;
    }
    auto t=Tick::now();auto& y=*lp.duals;
    int cap=std::min(160,batch*d.n()+4);
    Routes send;send.reserve(cap);
    std::set<Key> have;
    // In the deferred variant a complete RMP may already contain thousands
    // of columns. Recompute all prices first. If no negative exists in our
    // small library, go straight to the ordinary exact solver.
    if(late){
        const bool possible=std::any_of(st.candidates.begin(),st.candidates.end(),
            [&](auto& a){return price(d,a.r,y)<-tol;});
        if(!possible&&join.empty()){z.add+=sec(t);return false;}
    }
    for(auto& c:rmp.columns())have.emplace(c.route.startKey,c.route.customerSequence);
    auto submit=[&](const StageRoute& r,double rc){
        ensure(validTrial(d,r),"invalid edited route");
        if(detail){
            offerLog<<d.stage.stageId<<','<<st.calls<<','<<r.startKey<<','<<routeKey(r.customerSequence)
                    <<','<<rc<<','<<(r.startKey?y.externalStarts.at(r.startKey):0.)<<',';
            bool first=true;
            for(int id:r.customerSequence){
                if(!first)offerLog<<'|';first=false;offerLog<<y.customers.at(id);
            }
            offerLog<<'\n';
        }
        send.push_back(r);
    };
    if(transfer25&&st.calls>1){
        transferPrice25(d,y,cap,have,submit);
    }else if(join=="X"&&st.calls>1){
        auto derived=[&](int rank,const StageRoute& r,double){
            if(detail)skipLog<<d.stage.stageId<<','<<st.calls<<','<<r.startKey<<','
                             <<routeKey(r.customerSequence)<<','<<rank<<'\n';
            ++st.derived;
        };
        subsequencePrice(d,y,cap,have,submit,derived);
    }else if(!join.empty()&&st.calls>1&&d.n()<int(routeOptLong{}.size())){
        JoinPricing decoder(d,y,d.index.at(*w.fresh.begin()),cap);
        for(auto& action:decoder.run(cap,have))submit(action.r,action.rc);
    }else{
        // Across LP updates, trust the learned order but respond to a strong
        // current negative price. Reciprocal rank makes the same control usable
        // for logits and for the hand-scored insertion rule without recalibration.
        struct Eligible { double priority,rc; int rank; };
        std::vector<Eligible> choices;choices.reserve(st.candidates.size());
        // Renew nominations at each new dual. A variant that lost earlier
        // can be admitted once its sibling is present or no longer negative.
        std::vector<unsigned char> taken(pick==1?st.groups:0);
        for(int j=0;j<int(st.candidates.size());++j){
            auto& r=st.candidates[j].r;
            int group=st.candidates[j].family;
            if(pick==1&&taken.at(group))continue;
            double rc=price(d,r,y);
            if(rc>=-tol||have.contains({r.startKey,r.customerSequence}))continue;
            if(pick==1)taken[group]=1;
            choices.push_back({live?-rc/std::sqrt(1.+j):0.,rc,j});
            if(!gain&&!live&&!quota&&int(choices.size())==cap)break;
        }
        if(gain){
            if(detail){
                for(const auto& [i,v]:y.customers)
                    gainLog<<d.stage.stageId<<','<<st.calls<<','<<i<<','<<v<<'\n';
                for(const auto& [k,v]:y.externalStarts)
                    gainLog<<d.stage.stageId<<','<<st.calls<<','<<-k<<','<<v<<'\n';
            }
            st.eligibleGain+=int(choices.size());
            if(int(choices.size())>cap){
                ++st.contests;
                // The net gives a log weight once per ordered edit. At each
                // actual LP compare weight times the size of the violation.
                // Uniform weight is the pure current-price control. No score
                // changes feasibility, the true RC test, or exact pricing.
                const bool weighted=mode=="net";
                for(auto& c:choices)c.priority=weighted?
                    double(st.candidates[c.rank].value)+std::log(-c.rc):-c.rc;
                std::partial_sort(choices.begin(),choices.begin()+cap,choices.end(),[](auto& a,auto& b){
                    return a.priority==b.priority?a.rank<b.rank:a.priority>b.priority;
                });
                choices.resize(cap);
            }
        }
        if(live)std::sort(choices.begin(),choices.end(),[](auto& a,auto& b){
            return a.priority==b.priority?a.rank<b.rank:a.priority>b.priority;
        });
        if(quota){
            int limit=std::min(cap,int(choices.size()));
            int news=0;for(auto& c:choices)news+=st.candidates[c.rank].fresh;
            news=std::clamp(limit/5,std::max(0,limit-int(choices.size())+news),news);
            int olds=limit-news;
            std::erase_if(choices,[&](const Eligible& c){
                int& left=st.candidates[c.rank].fresh?news:olds;
                if(left==0)return true;
                --left;return false;
            });
        }
        for(auto& c:choices){
            auto& r=st.candidates[c.rank].r;
            double rc=c.rc;
            st.sentDrop+=st.candidates[c.rank].released!=0;
            if(reserve)st.served[c.rank]=1;
            submit(r,rc);
            if(int(send.size())==cap)break;
        }
    }
    std::sort(send.begin(),send.end(),[](auto& a,auto& b){
        return std::tie(a.startKey,a.customerSequence)<std::tie(b.startKey,b.customerSequence);
    });
    if(!cover.empty()&&st.calls==1)Completion{d,*w.fresh.begin()}.complete(send,proposal);
    auto prev=rmp.columns().size();
    for(const auto& q:send)observeAction(st.quoteTag,st.calls,q);
    if(!send.empty())rmp.addRoutes(send);
    ensure(rmp.columns().size()==prev+send.size(),"column acceptance");
    if(late)st.later+=int(send.size());
    z.addedH+=send.size();st.offered+=int(send.size());z.calls+=!send.empty();
    z.add+=sec(t);
    return !send.empty();
}
// Eligible only at the transition from early edit pricing to ordinary
// pricing. Preserve every column present before the first edit, and any
// basic, positive or tight edit. Re-solve before using a single price.
std::size_t releaseEdits(DVRP_RmpController& rmp,const RmpLpResult& lp) {
    if(!compact||st.trimmed||!st.calls||!st.offered||!root||mode.empty())return 0;
    st.trimmed=true;
    if(rmp.columns().size()!=st.prefix+st.offered)return 0;
    const auto count=rmp.cleanColumns(lp,tol,st.offered,st.prefix);
    ensure(count<=std::size_t(st.offered),"edit cleanup crossed prefix");
    st.removed=int(count);
    return count;
}
// One query per ordinary child. Each route is priced with the same witness
// as the native heuristic (including branches, cuts and vehicle prices).
// The caller has ruled out probes, phase I, perturbed LPs and ng trials.
bool atChild(const StageData& d,DVRP_RmpController& rmp,const RmpLpResult& lp,
             double (*evaluate)(const StageProblem&,const RmpDuals&,const PricedRoute&,bool)){
    if(!reserve||root||!st.calls||st.candidates.empty()||mode.empty())return false;
    auto t=Tick::now();
    ++st.queries;
    auto& y=*lp.duals;
    ensure(lp.stageId==d.stage.stageId&&!y.heuristicOnly&&!lp.relaxCapacity&&!lp.softBoxActive,
           "wrong stage or search-only child");
    Routes send;
    const int cap=std::min(160,batch*d.n()+4);
    int reviewed=0;
    for(auto& x:st.candidates){
        if(!compact&&st.served.at(&x-st.candidates.data()))continue;
        if(reviewed++==2*cap)break;
        auto& r=x.r;
        ++st.evaluated;
        const double rc=evaluate(d.stage,y,PricedRoute{r,x.cost,0.},false);
        if(rc>=-tol)continue;
        if(std::any_of(rmp.columns().begin(),rmp.columns().end(),[&](auto& c){
            return c.route.startKey==r.startKey&&c.route.customerSequence==r.customerSequence;}))continue;
        send.push_back(r);
        if(int(send.size())==cap)break;
    }
    if(!send.empty()){
        std::sort(send.begin(),send.end(),[](const StageRoute& a,const StageRoute& b){
            return std::tie(a.startKey,a.customerSequence)<std::tie(b.startKey,b.customerSequence);
        });
        auto count=rmp.columns().size();
        rmp.addRoutes(send);
        ensure(rmp.columns().size()==count+send.size(),"child edit acceptance");
        st.childOffers+=int(send.size());
        w.z.addedH+=send.size();++w.z.calls;
    }
    st.queryTime+=sec(t);
    return !send.empty();
}
// An empty child shortlist is never a node bound. The same unmodified
// pricing oracle checks it at the current true LP. In the scheduling
// control there is no shortlist and no assertion of historical coverage.
bool childFallback(){
    if((!trialPlain&&!trialBank)||!st.calls||root||mode.empty())return false;
    if(trialBank&&(!st.offered||st.candidates.empty()))return false;
    ++st.childTried;
    return true;
}
void childMeasured(std::size_t count){
    ensure(!root&&st.childReturns<st.childTried,"unexpected child price");
    ++st.childReturns;st.childZero+=!count;
}
int dump(){
    std::ifstream in(w.input);ensure(in.good(),"missing training states");
    std::ofstream bin("features.bin",std::ios::binary),meta("edits.txt");
    bin.exceptions(std::ios::badbit|std::ios::failbit);meta.exceptions(std::ios::badbit|std::ios::failbit);
    int cnt=0;
    while(true){
        StageProblem s;History h;double ref=-1;
        if(!inputStage(in,s,h,ref))break;
        ensure(ref==-1.&&s.stageId>0,"training state is not masked");
        StageData d(s);int x=0;
        for(auto& v:s.customers)if(!h.seen.contains(v.id)){ensure(!x,"multiple events in training");x=d.index.at(v.id);}
        ensure(x!=0,"no training event");begin();
        if(!h.pool.empty()){
            Engine e(d,h,x);e.generate();
            for(auto& b:st.candidates){
                bin.write(reinterpret_cast<const char*>(b.x.data()),sizeof(float)*F);
                meta<<cnt<<' '<<b.r.startKey<<' '<<routeKey(b.r.customerSequence)<<'\n';
            }
        }
        ++cnt;
    }
    ensure(in.eof()&&cnt>0,"incomplete training input");
    return 0;
}
} // namespace Edit25
