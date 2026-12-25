/* RouteOpt DVRP, GPL-3.0. Mixed weighted Rank-1 separation and node memory.
 * See the unified path-index formulation, sections 4 and 5a. */
#include "mixed_r1c.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>
#include <stdexcept>

namespace RouteOpt::Rank1Cuts::Mixed {
using namespace Cuts;

int fullCoefficient(const CutDefinition& cut,std::span<const int> sequence,int startKey) {
    long long sum=cut.initialNumerator(startKey);
    for(int i:sequence)sum+=multiplier(cut,i);
    if(sum/cut.denominator>std::numeric_limits<int>::max())
        throw std::overflow_error("mixed Rank-1 coefficient overflow");
    return int(sum/cut.denominator);
}

namespace {
using Pair=std::pair<int,int>;
Pair edge(int i,int j){return {std::min(i,j),std::max(i,j)};}

// Every possible reset is a boundary. Complete prefixes do not reset. Two
// boundaries with decreasing residues cannot both survive outside memory.
struct Conflicts {
    std::set<int> required;
    std::set<Pair> edges;
    void add(const CutDefinition& cut,const CutColumnView& col,SeparationWork& work) {
        int residue=cut.initialNumerator(col.startKey);
        bool wrapped=false;
        std::vector<Pair> boundaries;
        for(int i:col.customers) {
            work.check();
            if(const int w=multiplier(cut,i)) {
                residue+=w;
                if(residue>=cut.denominator){wrapped=true;residue-=cut.denominator;}
            }
            else if(!required.contains(i))boundaries.emplace_back(i,residue);
        }
        if(!wrapped)return; // All reset boundaries are already nondecreasing.
        for(auto [i,r]:boundaries)if(r>residue)required.insert(i);
        for(std::size_t t=0;t<boundaries.size();++t) {
            auto [j,b]=boundaries[t];
            if(required.contains(j))continue;
            for(std::size_t s=0;s<t;++s) {
                work.check();
                auto [i,a]=boundaries[s];
                if(a<=b || required.contains(i))continue;
                if(i==j){required.insert(j);break;}
                edges.insert(edge(i,j));
            }
        }
    }
    std::vector<int> cover(SeparationWork& work) {
        // Greedy maximum degree, deterministic ties. Remove redundant additions
        // in reverse order. Mandatory and inherited nodes can never be removed.
        std::map<int,std::set<int>> neighbors;
        for(auto [i,j]:edges) {
            work.check();
            if(required.contains(i) || required.contains(j))continue;
            neighbors[i].insert(j);neighbors[j].insert(i);
        }
        std::map<int,std::size_t> degree;
        for(const auto& [i,adj]:neighbors)degree[i]=adj.size();
        std::vector<int> added;
        while(!degree.empty()) {
            auto best=std::max_element(degree.begin(),degree.end(),[&](const auto& a,const auto& b){
                work.check();return a.second<b.second;});
            if(!best->second)break;
            const int i=best->first;
            required.insert(i);added.push_back(i);degree.erase(best);
            for(int j:neighbors.at(i)) {
                work.check();
                if(auto it=degree.find(j);it!=degree.end())--it->second;
            }
        }
        for(auto it=added.rbegin();it!=added.rend();++it) {
            const auto& adj=neighbors.at(*it);
            if(std::all_of(adj.begin(),adj.end(),[&](int j){work.check();return required.contains(j);}))
                required.erase(*it);
        }
        return {required.begin(),required.end()};
    }
};
}

bool growMemory(CutDefinition& cut,std::span<const CutColumnView> columns,
                const LmSrcSeparationOptions& options,SeparationWork& work) {
    std::map<int,Conflicts> conflicts;
    for(const auto& [k,mode]:options.startModes) {
        work.check();
        auto& rule=cut.byStart[k]; // Mixed rules stay node-based across ordinary arc conversions.
        auto& required=conflicts[k].required;
        required.insert(cut.customers.begin(),cut.customers.end());
        required.insert(rule.memory.begin(),rule.memory.end());
    }
    for(const auto& col:columns) {
        work.check();
        // Include signed solver noise as well: the final LP replay uses the
        // unprojected vector. Neither discovery filters nor supportTolerance apply.
        if(col.weight!=0)conflicts.at(col.startKey).add(cut,col,work);
    }
    for(auto& [k,graph]:conflicts) {
        work.check();
        auto memory=graph.cover(work);
        if(memory.size()>options.maxMemory)return false;
        cut.byStart.at(k).memory=std::move(memory);
    }
    return true;
}

namespace {
using Base=std::vector<int>;
using Amount=long double;
struct PairInfo {
    Amount together{}, score{}, maxExclusive{};
};
struct Source {
    int key;
    std::map<int,Amount> visits;
    std::map<Pair,Amount> together;
};
struct Posting {std::size_t column;int count;};
struct Column {Amount weight;std::size_t source;std::array<int,4> counts{};};

// Event masses use distinct customers per column. Only the sparse postings
// for coefficient evaluation count repeated ng visits with multiplicity.
struct Support {
    std::vector<Source> starts;
    std::vector<Column> columns;
    std::vector<std::vector<Posting>> postings;
    std::vector<Amount> mass;
    std::vector<bool> repeated;
    std::map<Pair,PairInfo> pairs;
    std::set<Pair> seeds;
    SeparationWork& work;

    Support(int n,std::span<const CutColumnView> views,const LmSrcSeparationOptions& o,
            SeparationWork& budget):postings(std::size_t(n)+1),mass(postings.size()),repeated(postings.size()),work(budget) {
        std::map<int,std::size_t> index;
        for(auto [k,mode]:o.startModes) {
            index.emplace(k,starts.size());starts.push_back({k,{},{}});
        }
        for(const auto& col:views) {
            work.check();
            if(!col.weight || col.customers.empty())continue;
            const auto source=index.at(col.startKey);
            Base ids;
            for(int i:col.customers) {
                work.check();
                auto& list=postings[i];
                if(list.empty() || list.back().column!=columns.size()){
                    list.push_back({columns.size(),1});ids.push_back(i);
                } else {
                    ++list.back().count;
                    if(col.weight>0)repeated[i]=true;
                }
            }
            columns.push_back({col.weight,source});
            if(col.weight<0)continue;
            auto& start=starts[source];
            for(std::size_t a=0;a<ids.size();++a) {
                const int i=ids[a];
                mass[i]+=col.weight;
                if(source)start.visits[i]+=col.weight;
                for(std::size_t b=0;b<a;++b) {
                    work.check();
                    const auto p=edge(i,ids[b]);
                    pairs[p].together+=col.weight;
                    if(source)start.together[p]+=col.weight;
                }
            }
        }
        using Ranked=std::pair<Amount,Pair>;
        auto rank=[&](std::vector<Ranked>& list) {
            std::sort(list.begin(),list.end(),[&](const auto& a,const auto& b){
                work.check();return a.first!=b.first?a.first>b.first:a.second<b.second;});
        };
        for(const auto& start:starts) {
            std::vector<Ranked> positive;
            for(auto a=start.visits.begin();a!=start.visits.end();++a)
                for(auto b=std::next(a);b!=start.visits.end();++b) {
                    work.check();
                    const Pair p{a->first,b->first};
                    const auto it=start.together.find(p);
                    const Amount both=it==start.together.end()?0:it->second;
                    const Amount x=a->second-both,y=b->second-both,s=std::min(x,y);
                    auto& info=pairs[p];
                    info.score=std::max(info.score,s);
                    // Only a vehicle with both exclusive modes can contribute
                    // beyond either individual positive coverage mass.
                    info.maxExclusive=std::max(info.maxExclusive,x+y);
                    if(s>0)positive.emplace_back(s,p);
                }
            rank(positive);
            for(std::size_t i=0;i<std::min(positive.size(),o.mixedPairsPerStart);++i)
                seeds.insert(positive[i].second);
        }
        if(seeds.size()<o.mixedPairsPerStart) {
            std::vector<Ranked> fallback;
            for(auto [p,info]:pairs)if(info.together>0)fallback.emplace_back(info.together,p);
            rank(fallback);
            for(auto [score,p]:fallback) {
                if(seeds.size()>=o.mixedPairsPerStart)break;
                seeds.insert(p);
            }
            for(int i=1;i<n && seeds.size()<o.mixedPairsPerStart;++i)
                for(int j=i+1;j<=n && seeds.size()<o.mixedPairsPerStart;++j) {
                    work.check();seeds.emplace(i,j);
                }
        }
    }
    PairInfo info(int i,int j) const {
        const auto it=pairs.find(edge(i,j));
        return it==pairs.end()?PairInfo{}:it->second;
    }
    bool promisingPair(int i,int j,double eps) const {
        if(repeated[i] || repeated[j])return true;
        // All admissible two-customer templates have 1 <= S < 2. A violating
        // binary pair either exceeds the mass of a single row or needs BOTH
        // exclusive modes from one car. Ignore negatives for an upper bound.
        const auto pair=info(i,j);
        return std::max({mass[i],mass[j],pair.together+pair.maxExclusive})>1.+eps;
    }
    bool priority(const Base& base,int vehicles) const {
        // Connected components of the induced customer co-visit graph.
        std::array<int,4> component{0,1,2,3};
        const int c=int(base.size());
        for(int a=0;a<c;++a)for(int b=0;b<a;++b)if(info(base[a],base[b]).together>0) {
            const int old=component[a],replacement=component[b];
            for(int i=0;i<c;++i)if(component[i]==old)component[i]=replacement;
        }
        unsigned all=0;
        for(int i=0;i<c;++i)all|=1u<<component[i];
        if(vehicles==1)return (all & (all-1))==0;
        int count=0;
        for(const auto& start:starts)if(start.key) {
            work.check();
            unsigned touched=0;
            for(int i=0;i<c;++i)if(start.visits.contains(base[i]))touched|=1u<<component[i];
            if(touched==all && ++count==vehicles)return true;
        }
        return false;
    }
    std::vector<Base> expand(int n,int target,int vehicles,std::size_t width) const {
        struct Entry {Base base;Amount score;bool priority;};
        std::vector<Entry> layer;
        for(auto [i,j]:seeds)layer.push_back({{i,j},info(i,j).score,false});
        for(int size=3;size<=target;++size) {
            std::set<Base> unique;
            for(const auto& entry:layer)for(int i=1;i<=n;++i) {
                work.check();
                auto base=entry.base;
                auto at=std::lower_bound(base.begin(),base.end(),i);
                if(at!=base.end() && *at==i)continue;
                base.insert(at,i);unique.insert(std::move(base));
            }
            layer.clear();
            for(const auto& base:unique) {
                work.check();
                Amount score=0;
                for(int i:base)for(int j:base)if(i<j)score+=info(i,j).score;
                layer.push_back({base,score,size==target && priority(base,vehicles)});
            }
            std::sort(layer.begin(),layer.end(),[&](const Entry& a,const Entry& b) {
                work.check();
                if(a.priority!=b.priority)return a.priority;
                return a.score!=b.score?a.score>b.score:a.base<b.base;
            });
            if(layer.size()>width)layer.resize(width);
        }
        std::vector<Base> out;
        for(auto& entry:layer)out.push_back(std::move(entry.base));
        return out;
    }
};

// There are at most three vehicle slots (at most five rows and c >= 2).
// dp[mask] holds the best injection of those slots into vehicles already
// processed. Descending masks prevent selecting the current vehicle twice.
constexpr int maxVehicles=3;
using Gains=std::array<Amount,maxVehicles>;
struct Assignment {
    Amount gain{-std::numeric_limits<Amount>::infinity()};
    std::array<int,maxVehicles> keys{};
};
Assignment match(const Support& data,const std::vector<Gains>& gains,int d) {
    std::array<Assignment,1<<maxVehicles> dp{};
    dp[0].gain=0;
    const int full=(1<<d)-1;
    for(std::size_t k=1;k<data.starts.size();++k) {
        data.work.check();
        for(int mask=full-1;mask>=0;--mask)if(std::isfinite(dp[mask].gain)) {
            for(int t=0;t<d;++t)if(!(mask&(1<<t))) {
                auto proposal=dp[mask];proposal.keys[t]=data.starts[k].key;
                proposal.gain+=gains[k][t];
                auto& current=dp[mask|(1<<t)];
                if(proposal.gain>current.gain ||
                   (proposal.gain==current.gain && proposal.keys<current.keys))current=proposal;
            }
        }
    }
    return dp[full];
}

struct Pattern {
    int denominator,rhs;
    std::vector<Base> assignments;
};
std::vector<Pattern> patterns(int c,int d) {
    std::vector<Pattern> out;
    for(auto plan:defaultPlans(c+d)) {
        const int sum=std::accumulate(plan.multipliers.begin(),plan.multipliers.end(),0);
        if(sum%plan.denominator==0 || sum>=c*plan.denominator)continue;
        Pattern pattern{plan.denominator,sum/plan.denominator,{}};
        auto& w=plan.multipliers;
        std::sort(w.begin(),w.end());
        // All distinct ordered customer weights. The matching already permutes
        // the remaining vehicle slots, so enumerate each multiset only once.
        do {
            if(std::is_sorted(w.begin()+c,w.end()))pattern.assignments.push_back(w);
        } while(std::next_permutation(w.begin(),w.end()));
        out.push_back(std::move(pattern));
    }
    return out;
}

class Evaluator {
    Support& data;
    std::vector<std::size_t> touched;
    std::vector<Gains> gains;
public:
    explicit Evaluator(Support& input):data(input),gains(input.starts.size()){}
    void project(const Base& base) {
        for(auto r:touched)data.columns[r].counts={};
        touched.clear();
        for(std::size_t i=0;i<base.size();++i)for(auto [r,count]:data.postings[base[i]]) {
            data.work.check();
            auto& hits=data.columns[r].counts;
            if(hits==std::array<int,4>{})touched.push_back(r);
            hits[i]=count;
        }
    }
    void evaluate(const Base& base,int d,const Pattern& pattern,double eps,
                  std::vector<LmSrcCandidate>& out) {
        const int c=int(base.size()),q=pattern.denominator;
        Amount best=eps;
        const Base* weights=nullptr;
        Assignment selected;
        for(const auto& w:pattern.assignments) {
            data.work.check();
            std::fill(gains.begin(),gains.end(),Gains{});
            Amount lhs=0;
            for(auto r:touched) {
                data.work.check();
                const auto& col=data.columns[r];
                long long numerator=0;
                for(int i=0;i<c;++i)numerator+=static_cast<long long>(w[i])*col.counts[i];
                lhs+=col.weight*(numerator/q);
                if(!col.source)continue;
                for(int t=0;t<d;++t)if(numerator%q+w[c+t]>=q)gains[col.source][t]+=col.weight;
            }
            const auto assignment=match(data,gains,d);
            const auto violation=lhs+assignment.gain-pattern.rhs;
            if(violation>best){best=violation;selected=assignment;weights=&w;}
        }
        if(!weights)return;
        CutDefinition cut;
        cut.family=CutFamily::LmSrc;cut.customers=base;
        cut.denominator=q;cut.rhs=pattern.rhs;
        cut.multipliers.assign(weights->begin(),weights->begin()+c);
        if(std::all_of(cut.multipliers.begin(),cut.multipliers.end(),[](int w){return w==1;}))
            cut.multipliers.clear();
        for(int t=0;t<d;++t)cut.vehicleWeights.emplace(selected.keys[t],weights->at(c+t));
        out.push_back({std::move(cut),double(best)});
    }
};
}

std::vector<LmSrcCandidate> discover(int n,std::span<const CutColumnView> columns,
    const LmSrcSeparationOptions& o,SeparationWork& work,SeparationStatistics& stats) {
    std::vector<LmSrcCandidate> out;
    if(n<2 || o.startModes.size()<2)return out;
    if(!o.startModes.contains(0) || !o.mixedPairsPerStart || !o.mixedBeamWidth ||
       o.maxBaseSize<3 || o.maxBaseSize>5)throw std::invalid_argument("invalid mixed R1C search configuration");
    Support data(n,columns,o,work);
    stats.mixedSeeds=data.seeds.size();
    Evaluator evaluator(data);
    for(int c=2;c<=std::min(n,o.maxBaseSize-1);++c) {
        for(int d=1;c+d<=o.maxBaseSize && std::size_t(d)<data.starts.size();++d) {
            const auto plans=patterns(c,d);
            if(plans.empty())continue;
            auto inspect=[&](const Base& base) {
                evaluator.project(base);
                for(const auto& plan:plans) {
                    evaluator.evaluate(base,d,plan,o.violationTolerance,out);
                    ++stats.mixedEvaluations;
                }
            };
            if(c==2) {
                for(int i=1;i<n;++i)for(int j=i+1;j<=n;++j) {
                    work.check();
                    if(data.promisingPair(i,j,o.violationTolerance))inspect({i,j});
                }
            } else {
                for(const auto& base:data.expand(n,c,d,o.mixedBeamWidth))inspect(base);
            }
        }
    }
    std::sort(out.begin(),out.end(),[&](const auto& a,const auto& b){
        work.check();
        return a.violation!=b.violation?a.violation>b.violation:key(a.definition)<key(b.definition);
    });
    stats.mixedViolated=out.size();
    if(out.size()>o.maxCandidates)out.resize(o.maxCandidates);
    return out;
}
}
