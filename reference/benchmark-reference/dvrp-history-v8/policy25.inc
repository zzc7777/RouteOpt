// One shared attention policy over the set of complete, feasible edits.
// No arc head, no scores for paths that have no parent in the preceding stage.
constexpr int F=36,H=16;
using Features=std::array<float,F>;
using Vec=std::array<float,H>;
struct Edit {
    StageRoute r;
    int parent=-1,released=0,family=-1;
    bool planned{},fresh{},same{};
    double cost{},delta{},room{},slack{},waiting{},elapsed{},oldrc{},wt{},freq{},raw{},next{},prior{};
    float value{};
    Features x{};
    Vec h{};
};
struct Policy {
    bool graph{},choice{};
    float w[H*F],bias[H],query[H],joint[2*H*H],b[H],head[H];
    void load(const std::string& filename){
        std::ifstream src(filename);std::string label;int d=0,k=0;
        src>>label>>d>>k;choice=label=="CHOICE25";graph=choice||label=="INCIDENCE25";
        ensure((graph||label=="COLUMN25")&&d==F&&k==H,"wrong route policy");
        auto read=[&](auto& a){for(float& v:a){src>>v;ensure(src&&std::isfinite(v),"invalid policy");}};
        read(w);read(bias);read(query);read(joint);read(b);read(head);
        ensure(!(src>>label),"trailing data");
    }
    static float dot(const float* a,const float* b,int n){
        float s=0;for(int i=0;i<n;++i)s+=a[i]*b[i];return s;
    }
    // One column -> current master row -> column attention pass. Customers
    // share a row. Two histories from the same external vehicle also compete.
    // Gaps for static arcs are never predicted. No old column means no node.
    void incidence(std::vector<Edit>& actions,float mx)const{
        std::map<int,int> pos;
        for(auto& e:actions){
            if(e.r.startKey)pos.emplace(-e.r.startKey,int(pos.size()));
            for(int j:e.r.customerSequence)pos.emplace(j,int(pos.size()));
        }
        std::vector<float> mass(pos.size());
        std::vector<Vec> state(pos.size());
        for(auto& a:actions){
            float v=std::exp(std::max(-30.f,a.value-mx));
            auto send=[&](int id){
                int index=pos.at(id);mass[index]+=v;
                for(int j=0;j<H;++j)state[index][j]+=a.h[j]*v;
            };
            if(a.r.startKey)send(-a.r.startKey);
            for(int j:a.r.customerSequence)send(j);
        }
        for(int i=0;i<int(pos.size());++i){
            for(int j=0;j<H;++j)state[i][j]/=mass[i];
        }
        for(auto& a:actions){
            Vec z{};
            auto receive=[&](int id){
                auto& v=state[pos.at(id)];
                for(int j=0;j<H;++j)z[j]+=v[j];
            };
            if(a.r.startKey)receive(-a.r.startKey);
            for(int j:a.r.customerSequence)receive(j);
            auto count=a.r.customerSequence.size()+int(a.r.startKey!=0);
            for(auto& v:z)v/=float(count);
            a.value=0;
            for(int i=0;i<H;++i){
                auto w2=&joint[2*i*H];
                a.value+=head[i]*std::max(0.f,b[i]+dot(w2+H,z.data(),H)+dot(w2,a.h.data(),H));
            }
            ensure(std::isfinite(a.value),"bad incidence score");
        }
    }
    // Options with the same surviving order compete with a zero-logit
    // outside option. Group by the actual old order, not by the source
    // index: two old columns can collapse to the same surviving suffix.
    static int families(std::vector<Edit>& actions,int event){
        std::map<std::vector<int>,int> groups;
        for(auto& a:actions){
            auto order=a.r.customerSequence;
            std::erase(order,event);
            ensure(!order.empty(),"no retained order");
            a.family=groups.emplace(std::move(order),int(groups.size())).first->second;
        }
        return int(groups.size());
    }
    static void posterior(std::vector<Edit>& actions,int count){
        std::vector<double> denom(count);
        for(const auto& a:actions){
            const int k=a.family;
            const double s=a.value,d=denom.at(k);
            denom[k]=std::max(s,d)+std::log1p(std::exp(-std::abs(s-d)));
        }
        for(std::size_t i=0;i<actions.size();++i){
            auto& v=actions[i].value;
            v=float(v-denom[actions[i].family]);
            ensure(std::isfinite(v)&&v<=0.f,"invalid repair probability");
        }
    }
    void predict(std::vector<Edit>& actions,int count)const{
        float mx=-1.e30f;
        for(auto& a:actions){
            for(int j=0;j<H;++j)a.h[j]=std::max(0.f,bias[j]+dot(&w[j*F],a.x.data(),F));
            a.value=dot(query,a.h.data(),H);mx=std::max(mx,a.value);
        }
        if(graph){incidence(actions,mx);if(choice)posterior(actions,count);return;}
        Vec avg{},shift{};
        float mass=0;
        for(auto& a:actions){
            float e=std::exp(a.value-mx);mass+=e;
            for(int j=0;j<H;++j)avg[j]+=e*a.h[j];
        }
        for(float& v:avg)v/=mass;
        for(int i=0;i<H;++i)shift[i]=b[i]+dot(&joint[(2*i+1)*H],avg.data(),H);
        for(auto& a:actions){
            a.value=0;
            for(int i=0;i<H;++i)
                a.value+=head[i]*std::max(0.f,shift[i]+dot(&joint[2*i*H],a.h.data(),H));
            ensure(std::isfinite(a.value),"nonfinite rank");
        }
    }
};
