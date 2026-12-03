// Standalone C++17 control-plane QA model. No AudioEngine activation.
// All edges (including inactive, bypassed, retiring) conservatively constrain order.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>
#include <array>
namespace {
struct Edge { unsigned src,dst; bool side,active,bypassed,retiring; float gain; };
struct Graph { unsigned n; std::vector<unsigned> order; std::vector<Edge> edges; };
struct Plan { std::vector<std::vector<unsigned>> waves,incoming; unsigned sharedPairs=0; };
bool prepare(const Graph& g,Plan& out) {
    if(!g.n||g.n>128||g.order.size()!=g.n||g.edges.size()>8192)return false;
    Plan p; p.incoming.resize(g.n);
    std::vector<unsigned> rank(g.n,g.n),level(g.n,0);
    for(unsigned i=0;i<g.n;++i){auto n=g.order[i];if(n>=g.n||rank[n]!=g.n)return false;rank[n]=i;}
    for(unsigned e=0;e<g.edges.size();++e){const auto& x=g.edges[e];
        if(x.src>=g.n||x.dst>=g.n||rank[x.src]>=rank[x.dst])return false;
        p.incoming[x.dst].push_back(e);
    }
    for(auto n:g.order){auto& list=p.incoming[n];
        std::stable_sort(list.begin(),list.end(),[&](unsigned a,unsigned b){return rank[g.edges[a].src]<rank[g.edges[b].src];});
        for(auto e:list)level[n]=std::max(level[n],level[g.edges[e].src]+1);
        if(p.waves.size()<=level[n])p.waves.resize(level[n]+1);
        p.waves[level[n]].push_back(n);
        for(unsigned i=0;i<list.size();++i)for(unsigned j=0;j<i;++j){const auto& a=g.edges[list[i]];const auto& b=g.edges[list[j]];
            if(a.src!=b.src&&a.side==b.side&&level[a.src]==level[b.src])++p.sharedPairs;
        }
    }
    out=std::move(p);return true;
}
constexpr unsigned samples=128;
using PCM=std::array<float,samples>;
struct State { PCM audio{},side{},output{}; };
void dsp(State& s,unsigned node){for(unsigned i=0;i<samples;++i){
    const float input=float(int((i+node)%17)-8)*0.03125f;
    s.output[i]=(s.audio[i]+input)*0.5f+s.side[i]*0.125f;
}}
void add(const Edge& e,const PCM& source,State& dest){if(!e.active||e.bypassed)return;auto& buf=e.side?dest.side:dest.audio;
    for(unsigned i=0;i<samples;++i)buf[i]+=source[i]*e.gain;
}
std::uint64_t checks=0,pcm=0;
void check(bool v){++checks;if(!v)throw std::runtime_error("failed check");}
void compare(const Graph& g,std::mt19937& rng,unsigned& hazards,unsigned& maxWidth){
    Plan p;check(prepare(g,p));hazards+=p.sharedPairs;
    std::vector<State> serial(g.n),planned(g.n);std::vector<bool> done(g.n,false);
    for(auto n:g.order){dsp(serial[n],n);for(const auto& e:g.edges)if(e.src==n)add(e,serial[n].output,serial[e.dst]);}
    for(auto wave:p.waves){maxWidth=std::max(maxWidth,unsigned(wave.size()));std::shuffle(wave.begin(),wave.end(),rng);
        for(auto n:wave){check(!done[n]);for(auto e:p.incoming[n]){check(done[g.edges[e].src]);add(g.edges[e],planned[g.edges[e].src].output,planned[n]);}dsp(planned[n],n);}
        for(auto n:wave)done[n]=true;
    }
    for(unsigned n=0;n<g.n;++n){check(done[n]);for(unsigned i=0;i<samples;++i){
        check(serial[n].audio[i]==planned[n].audio[i]);check(serial[n].side[i]==planned[n].side[i]);check(serial[n].output[i]==planned[n].output[i]);pcm+=3;
    }}
}
}
int main(){try{
    std::mt19937 rng(34133);unsigned hazards=0,maxWidth=0;
    Graph fan{5,{0,1,2,3,4},{{0,3,false,true,false,false,1e8f},{1,3,false,true,false,false,-1e8f},{2,3,false,true,false,false,1.f},{0,3,true,true,false,false,1.f},{1,3,true,true,false,false,1.f},{3,4,false,true,false,true,1.f}}};
    compare(fan,rng,hazards,maxWidth);
    for(unsigned t=0;t<512;++t){Graph g{unsigned(8+rng()%25),{}, {}};g.order.resize(g.n);std::iota(g.order.begin(),g.order.end(),0);std::shuffle(g.order.begin(),g.order.end(),rng);
        for(unsigned i=0;i<g.n;++i)for(unsigned j=i+1;j<g.n;++j)if(rng()%4==0){
            for(unsigned k=0;k<1+(rng()%2);++k)g.edges.push_back({g.order[i],g.order[j],bool(rng()%2),rng()%5!=0,rng()%7==0,rng()%9==0,float(int(rng()%9)-4)*0.25f});
        }
        compare(g,rng,hazards,maxWidth);
    }
    Plan p;check(prepare(fan,p));const auto before=p.waves;
    for(unsigned t=0;t<6;++t){auto bad=fan;switch(t){case 0:bad.order[0]=bad.order[1];break;case 1:bad.order.pop_back();break;case 2:bad.edges[0].src=bad.n;break;case 3:bad.edges[0].dst=bad.n;break;case 4:bad.edges.push_back({4,0,false,true,false,false,1});break;case 5:bad.edges.push_back({0,0,false,false,true,true,0});break;}
        check(!prepare(bad,p));check(p.waves==before);
    }
    std::printf("APEX_ROUTING_PLAN graphs=513 checks=%llu pcm_compared=%llu shared_edge_pairs=%u max_wave=%u negative_cases=6 failures=0\n",(unsigned long long)checks,(unsigned long long)pcm,hazards,maxWidth);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
