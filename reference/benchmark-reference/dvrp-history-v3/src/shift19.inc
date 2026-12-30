// Root only. This policy can propose *when* to ask the ordinary exact oracle;
// decisions never certify an LP, a bound, a route or an integer solution.
namespace Shift19 {
struct Trial {
    bool decided{},active{},finished{},uncovered{};
    int tries{},offered{},n{},graph{},actions{},supply{};
    double exact{},first{},cost{},head{},gap{};
    std::vector<double> state;
};
thread_local Trial t;
struct Later {bool proved{}; int count{},offered{},episodes{},calls{},negative{}; double seconds{};};
thread_local Later post;
thread_local bool after,feedback;
void seen(std::size_t count){
    if(!after||post.proved)return;
    ++post.count;post.offered+=int(count);
}
bool later(){
    return after&&post.proved&&(!feedback||(post.count>0&&post.count<=3&&post.offered<=250));
}
void noteLater(const RootCgIteration& log,std::size_t count,bool fresh){
    ensure(later()&&log.pricingLevel==PricingLevel::Exact&&log.phase==RmpPhase::Cost&&!log.softBoxActive,
            "19 later epochs require real full price");
    post.episodes+=fresh;++post.calls;post.negative+=int(count);post.seconds+=log.pricingSeconds;
}
thread_local std::string mode;
thread_local int limit,cols;
thread_local std::array<double,93> theta;
double predict(const std::vector<double>& x){
    double s=theta[92];
    for(size_t k=0;k<6;++k){
        double h=theta[80+k];
        for(size_t j=0;j<10;++j)h+=(x[j]-theta[j])/theta[10+j]*theta[20+j*6+k];
        s+=std::tanh(h)*theta[86+k];
    }
    return s;
}
void encode(const StageData& d){
    const double n=d.n(),e=d.stage.externalStarts.size(),h=std::max(1.,d.stage.returnDepot.deadline);
    double width=0.,load=0.;
    for(const auto& a:d.stage.customers){
        width+=std::max(0.,a.dueDate-std::max(d.stage.currentTime,a.readyTime));
        load+=a.demand;
    }
    t.state={std::log1p(n),std::log1p(e),std::log1p(double(w.past.pool.size())),std::log1p(double(t.graph)),
        std::log1p(double(t.actions)),std::log1p(t.actions/(n+e)),
        std::log1p(t.actions/double(std::max(1,t.graph))),t.gap/std::max(t.gap+t.head,1.),
        width/(n*h),load/(n*std::max(1.,d.stage.originStart.remainingCapacity))};
}
void init(){
    feedback=option("HP_AFTER19")=="feedback";
    after=option("HP_AFTER19")=="1"||feedback;
    if(after)ensure(w.replay&&option("HP_TEACH").empty(),"19 reprojection only available in isolated replay");
    mode=option("HP_SHIFT19");
    if(mode.empty())return;
    ensure(w.replay&&option("HP_TEACH").empty(),"19 requires isolated replay");
    ensure(mode=="direct"||mode=="transfer"||mode=="log"||mode=="size"||mode=="learned"||mode=="count"||mode=="small","19 invalid policy");
    ensure((mode=="direct"||mode=="small")?w.configured=="cold":Rebuild18::enabled(),"19 incompatible history source");
    if(mode=="learned"){
        std::ifstream f(option("HP_HEAD19"));
        int v=0,n=0,h=0;
        ensure(bool(f>>v>>n>>h)&&v==19&&n==10&&h==6,"invalid 19 head");
        for(auto& x:theta)ensure(bool(f>>x)&&std::isfinite(x),"invalid stop coefficients");
        for(int i=10;i<20;++i)ensure(theta[i]>0,"invalid scale");
        std::string extra;ensure(!(f>>extra),"extra head coefficients");
    }
    limit=std::stoi(option("HP_TRIES19","1"));
    cols=std::stoi(option("HP_MAXADD19","250"));
    ensure(limit>=1&&limit<=10&&cols>=1,"19 attempts");
}
void reset(){t=Trial{};post=Later{};}
void close(){t.finished=true;t.active=false;post.proved=true;}
bool mayRetry(){return Rebuild18::ancestor&&!t.decided&&Rebuild18::mem.rounds==2;}
bool decide(const StageData& d,const RmpLpResult& lp){
    if(mode.empty()||t.finished||d.stage.stageId==0||w.fresh.size()!=1)return false;
    if(t.decided)return t.active;
    if(mode!="direct"&&mode!="small"&&(!w.ready||Rebuild18::mem.rounds<1||!w.z.calls))return false;
    if(Rebuild18::ancestor&&Rebuild18::mem.rounds<2)return false;
    const auto begin=Tick::now();
    t.decided=true;t.n=d.n();t.actions=Rebuild18::mem.candidates;
    t.supply=Rebuild18::mem.submitted;t.graph=Rebuild18::mem.gen;
    t.head=*lp.objective;t.gap=w.z.firstVal-t.head;
    t.active=mode=="size"?t.n<=15:mode!="log";
    if(mode=="small")t.active=t.n<=7;
    if(mode=="count"){
        if(!Rebuild18::ancestor)t.active=t.actions<=800;
        else {
            // Bound the number of reanchored+insertion candidates the all-action
            // method would attempt on these seeds. Do not construct any of them.
            std::size_t variants=0;
            for(const auto& a:Rebuild18::mem.choices){
                variants+=std::min<std::size_t>(2,Rebuild18::mem.starts.size())*(a.sequence.size()+2);
                if(variants>800)break;
            }
            t.active=variants<=800;
        }
    }
    if(mode=="learned"){
        encode(d);
        t.active=t.actions<=1600&&predict(t.state)>=std::log(4.);
    }
    if(t.active)w.z.done=true;
    t.cost+=sec(begin);
    return t.active;
}
void observe(const RootCgIteration& log,std::size_t count){
    ensure(t.active&&log.pricingLevel==PricingLevel::Exact&&log.phase==RmpPhase::Cost&&!log.softBoxActive,
           "19 requires original unperturbed EXACT");
    if(!t.tries)t.first=log.pricingSeconds;
    ++t.tries;t.offered+=int(count);t.exact+=log.pricingSeconds;
    if(!count||t.tries>=limit||count>=size_t(cols)){
        t.finished=true;t.active=false;
        if(count){t.uncovered=true;Rebuild18::unmask();}
    }
}
void report(const StageProblem& s){
    if(after&&w.replay){
        std::ofstream h("later19.csv");h.exceptions(std::ios::badbit|std::ios::failbit);
        h<<"root_passes,root_offered,closed,episodes,calls,negative,seconds\n"<<std::setprecision(12)<<post.count<<','<<post.offered<<','<<post.proved<<','<<post.episodes
         <<','<<post.calls<<','<<post.negative<<','<<post.seconds<<'\n';
    }
    if(mode.empty()||!w.replay)return;
    std::ofstream f("shift19.csv");
    f.exceptions(std::ios::badbit|std::ios::failbit);
    if(mode=="learned"&&!t.state.empty()){
        std::ofstream g("head19.csv");g.exceptions(std::ios::badbit|std::ios::failbit);
        g<<std::setprecision(17)<<predict(t.state);
        for(double x:t.state)g<<','<<x;
        g<<'\n';
    }
    f<<"stage,decided,early,candidates,hit_limit,early_s,first_s,choice_s,projected,actions,supplied,head,improvement\n"
     <<std::setprecision(12)<<s.stageId<<','<<t.decided<<','<<t.tries<<','<<t.offered<<','<<t.uncovered<<','
     <<t.exact<<','<<t.first<<','<<t.cost<<','<<t.graph<<','<<t.actions<<','<<t.supply<<','<<t.head<<','<<t.gap<<'\n';
}
}