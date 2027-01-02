// Inside Edit25. The graph is built on OLD visit occurrences, before there
// is any child route. Each visit exchanges information via its parent order
// and via all other prior orders containing the same still-active customer.
namespace Rewrite27 {
constexpr int Inputs=36,Width=16,Outputs=8;
using X=std::array<float,Inputs>;
using Z=std::array<float,Width>;
using Y=std::array<float,Outputs>;
struct Graph {
    std::vector<int> order,customer,offset{0};
    std::vector<X> x;
    int n{};
};
struct Model {
    float local[Width*Inputs],bias[Width],query[2*Width],joint[3*Width*Width],b[Width],
          head[Outputs*Width],intercept[Outputs];
    bool loaded{};
    void load(const std::string& name){
        loaded=false;
        std::ifstream file(name);
        std::string tag;
        ensure(std::getline(file,tag)&&tag=="REWRITE27 36 16 8","wrong edit model");
        auto read=[&](auto& row){
            for(auto& a:row)ensure((file>>a)&&std::isfinite(a),"bad pointer weight");
        };
        read(local);read(bias);read(query);read(joint);read(b);read(head);read(intercept);
        ensure(!(file>>tag)&&file.eof(),"trailing pointer weight");loaded=true;
    }
    static float dot(const float* row,const float* z,int size){
        float y=0.f;for(int i=0;i<size;++i)y+=row[i]*z[i];return y;
    }
    std::vector<Y> predict(const Graph& g)const{
        const int n=int(g.x.size()),m=int(g.offset.size())-1;
        ensure(loaded&&n>0&&g.offset.back()==n,"bad graph layout");
        std::vector<Z> hidden(n);
        for(int j=0;j<n;++j)for(int i=0;i<Width;++i)
            hidden[j][i]=std::max(0.f,bias[i]+dot(&local[i*Inputs],g.x[j].data(),Inputs));
        auto messages=[&](const auto& index,int size,const float* q){
            std::vector<float> mx(size,-1.e30f),sum(size),logits(n);
            std::vector<Z> block(size);
            for(int j=0;j<n;++j){
                const int k=index[j];
                logits[j]=dot(q,hidden[j].data(),Width);
                mx[k]=std::max(mx[k],logits[j]);
            }
            for(int j=0;j<n;++j){
                const int k=index[j];const float a=std::exp(std::max(-30.f,logits[j]-mx[k]));
                sum[k]+=a;
                for(int t=0;t<Width;++t)block[k][t]+=a*hidden[j][t];
            }
            for(int k=0;k<size;++k)if(sum[k]>0.f)
                for(auto& a:block[k])a/=sum[k];
            return block;
        };
        const auto parent=messages(g.order,m,query);
        const auto other=messages(g.customer,g.n+1,query+Width);
        std::vector<Y> values(n);
        for(int j=0;j<n;++j){
            Z temp;
            for(int t=0;t<Width;++t){
                auto w=&joint[t*3*Width];
                temp[t]=std::max(0.f,b[t]+dot(w,hidden[j].data(),Width)
                        +dot(w+Width,parent[g.order[j]].data(),Width)
                        +dot(w+2*Width,other[g.customer[j]].data(),Width));
            }
            for(int i=0;i<Outputs;++i){
                float v=intercept[i]+dot(head+i*Width,temp.data(),Width);
                ensure(std::isfinite(v),"invalid pointer output");
                values[j][i]=v;
            }
        }
        return values;
    }
};

// Pointer indices are zero-based and inclusive within the projected old
// order. Rank the two boundaries jointly subject to a nonempty survivor.
// The maximum span is m-1 or m-2, so the lower bound for i only takes
// values 0, 1 and 2. Three prefix maxima suffice, even on long routes.
struct Span {
    int i=-1,j=-1;
    float value=-1.e30f;
};
inline Span point(const Y* v,int m,int take){
    const int cap=m-2+take;
    if(cap<1)return {};
    const int a=4+2*take;
    Span result;
    int top[3]={-1,-1,-1};
    for(int j=0;j<m;++j){
        const int lo=std::max(0,j-cap+1);
        for(int b=0;b<=std::min(2,j);++b)
            if(top[b]<0||v[j][a]>v[top[b]][a])top[b]=j;
        int i=top[lo];
        float value=v[i][a]+v[j][a+1];
        if(value>result.value||(value==result.value&&std::tie(i,j)<std::tie(result.i,result.j)))
            result={i,j,value};
    }
    return result;
}
inline void test(){
    unsigned state=27;
    for(int r=0;r<800;++r){
        const int n=r%32+1;
        std::vector<Y> a(n);
        for(auto& row:a)for(auto& t:row){
            state=1664525u*state+1013904223u;t=float((state>>8)%19)-9.f;
        }
        for(int x=0;x<2;++x){
            Span obtained=point(a.data(),n,x),expected;
            for(int i=0;i<n;++i)for(int j=i;j<n&&j-i+1<=n-2+x;++j){
                float score=a[i][4+2*x]+a[j][5+2*x];
                if(score>expected.value)expected={i,j,score};
            }
            ensure(expected.i==obtained.i&&expected.j==obtained.j,"invalid optimal boundaries");
        }
    }
}
thread_local std::string policy;
thread_local Model model;
thread_local std::ofstream edits,graph,visits;
} // namespace Rewrite27
