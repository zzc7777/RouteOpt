// One small, offline-trained graph model. No solver or Python dependencies.
#pragma once
#include "market26.hpp"
#include <fstream>
#include <string>

namespace history26 {
struct Network {
    using Vec=std::array<float,H>;
    struct Layer {
        std::array<float,H*H> q,k;
        std::array<float,E> e;
        std::array<float,2*H*H> u;
        Vec bias;
    };
    std::array<float,F*H> w;
    Vec bias,readout;
    std::array<Layer,2> layers;
    float scalar{};
    bool ready{};

    void load(const std::string& path){
        ready=false;
        std::ifstream in(path);
        std::string title;
        require26(std::getline(in,title)&&title=="REPAIR26 24 6 16 2","wrong repair network");
        auto value=[&](float& a){
            require26((in>>a)&&std::isfinite(a),"invalid network parameter");
        };
        auto read=[&](auto& t){for(auto& a:t)value(a);};
        read(w);read(bias);
        for(auto& layer:layers){
            read(layer.q);read(layer.k);read(layer.e);read(layer.u);read(layer.bias);
        }
        read(readout);value(scalar);
        require26(!(in>>title)&&in.eof(),"trailing repair parameters");
        ready=true;
    }

    static float dot(const float* u,const float* v,int n){
        float t=0.f;for(int i=0;i<n;++i)t+=u[i]*v[i];return t;
    }
    std::vector<float> predict(const Graph& g)const{
        const int m=int(g.node.size());
        require26(ready&&m>0&&g.edge.size()==std::size_t(m)*m&&g.mask.size()==g.edge.size(),
                  "graph/layout mismatch");
        std::vector<Vec> h(m),q(m),k(m),out(m);
        std::vector<float> att(m);
        Sequence active;
        for(int i=0;i<m;++i)for(int a=0;a<H;++a)
            h[i][a]=std::max(0.f,bias[a]+dot(w.data()+a*F,g.node[i].data(),F));
        for(const auto& layer:layers){
            for(int i=0;i<m;++i)for(int a=0;a<H;++a){
                q[i][a]=dot(layer.q.data()+a*H,h[i].data(),H);
                k[i][a]=dot(layer.k.data()+a*H,h[i].data(),H);
            }
            for(int i=0;i<m;++i){
                active.clear();
                float peak=-std::numeric_limits<float>::infinity();
                for(int j=0;j<m;++j)if(g.mask[i*m+j]){
                    att[j]=dot(q[i].data(),k[j].data(),H)/std::sqrt(float(H))+
                           dot(g.edge[i*m+j].data(),layer.e.data(),E);
                    peak=std::max(peak,att[j]);active.push_back(j);
                }
                float mass=0.f;
                for(int j:active)mass+=(att[j]=std::exp(att[j]-peak));
                require26(mass>0.f&&std::isfinite(mass),"empty attention");
                Vec mean{};
                for(int j:active){
                    float scale=att[j]/mass;
                    for(int a=0;a<H;++a)mean[a]+=scale*h[j][a];
                }
                for(int a=0;a<H;++a){
                    auto u=layer.u.data()+a*2*H;
                    out[i][a]=std::max(0.f,layer.bias[a]+dot(u,h[i].data(),H)+dot(u+H,mean.data(),H));
                }
            }
            h.swap(out);
        }
        std::vector<float> pred(m);
        for(int i=0;i<m;++i){
            pred[i]=dot(readout.data(),h[i].data(),H)+scalar;
            require26(std::isfinite(pred[i]),"nonfinite prediction");
        }
        return pred;
    }
};
} // namespace history26
