// Exercise both stereo trajectories against the scalar UI tap equations,
// including phase wrap, minimum delays and the feedback return.
#include "../../My DAW/DAW_Core/Source/EssentialFX/ApexEssentialEngines.h"
#include <cstdio>
#include <cstring>

namespace {
using namespace APEX::EssentialFX;

template<bool chorus>
bool check(double sr, int count, int& checked) {
    Modulation engine;
    engine.prepare(sr);
    Delay lines[2];
    for (auto& line : lines) line.prepare(size_t(sr*.08)+8);
    const auto pole=[sr](double hz){return float(1-std::exp(-2*pi*hz/sr));};
    const float bassPole=pole(115), airPole=pole(9300), feedbackPole=pole(6400), dcPole=pole(65);
    float bass[2]{}, air[2]{}, previous[2]{}, dc[2]{}, loop[2]{};
    std::uint32_t seed=49;
    auto random=[&](){seed=1664525u*seed+1013904223u;return float(seed>>8)*0x1p-24f;};
    double t=0;
   #if defined(APEX_LITE) && APEX_LITE
    Modulation::TapFrame frames[Modulation::tileSize];
    int next=0, prepared=0;
   #endif
    for(int n=0;n<count;++n) {
        const bool sweep=n<50000;
        const float hz=sweep?.02f+(chorus?5.98f:9.98f)*random():(chorus?6.f:10.f);
        const float depth=sweep?100*random():100.f;
        const float delay=chorus?(sweep?8+22*random():8.f):(sweep?.2f+9.8f*random():.2f);
        const float spread=chorus?(sweep?100*random():100.f):(sweep?180*random()-90:-90.f);
        const float mix=sweep?100*random():77.f;
        const float dry[2]{random()-.5f,random()-.5f};
        float actual[2]{dry[0],dry[1]};
       #if defined(APEX_LITE) && APEX_LITE
        if (Modulation::canTile && !sweep) {
            if (next==prepared) {
                next=0;
                // Alternate short partial blocks and full tiles at phase wrap.
                prepared=std::min(count-n,1+(n/17)%Modulation::tileSize);
                engine.prepareTaps<chorus>(frames,prepared,hz,depth,delay,spread);
            }
            engine.render<chorus>(actual[0],actual[1],hz,depth,delay,spread,mix,&frames[next++]);
        }
        else
       #endif
            engine.tick(actual[0],actual[1],chorus,hz,depth,delay,spread,mix);
        for (int c=0;c<2;++c) {
            auto& line=lines[c];
            const float intensity=depth*.01f, feedback=chorus?0.f:spread*.01f;
            const float colour=chorus?1.f:std::min(1.f,intensity+std::abs(feedback));
            const auto tap=[&](int v){
                return line.readModulated(Modulation::tapMs(chorus,t,v,c,hz,depth,delay,spread)*float(sr*.001));
            };
            float delayed=0;
            if constexpr(chorus) {
                const float weight[]{.34f,.38f,.28f};
                for(int v=0;v<3;++v) delayed+=weight[v]*tap(v);
                line.push(dry[c]);
                delayed*=1.f+.39f*std::min(1.f,intensity*3.f);
            } else {
                delayed=tap(0);
                dc[c]+=dcPole*(delayed-dc[c]);
                loop[c]+=feedbackPole*((delayed-dc[c])-loop[c]);
                const float regen=loop[c]/std::sqrt(1.f+1.6f*loop[c]*loop[c]);
                line.push(dry[c]+feedback*regen);
                delayed*=1.f-.32f*feedback*feedback;
            }
            bass[c]+=bassPole*(delayed-bass[c]);
            air[c]+=airPole*(delayed-air[c]);
            const float body=delayed-(chorus?.56f:.24f)*bass[c]-(chorus?.38f:.27f)*(delayed-air[c]);
            const auto residual=[](float x){return x/std::sqrt(1.f+.68f*x*x)-x;};
            const float mid=.5f*(body+previous[c]);
            const float shaped=body+.5f*(residual(mid)+residual(body));
            previous[c]=body;
            const float wet=delayed+colour*(shaped-delayed);
            const float amount=mix*.01f;
            const float blend=1.f+(chorus?.95f:.64f)*amount*(1.f-amount);
            const float expected=amount==0.f?dry[c]:blend*((1.f-amount)*dry[c]+amount*wet);
            if(!std::isfinite(actual[c]) || std::memcmp(&actual[c],&expected,sizeof(expected))) {
                std::fprintf(stderr,"Mismatch %s at %.0f Hz n=%d c=%d %.9g vs %.9g\n",
                             chorus?"Bloom":"Flux",sr,n,c,double(actual[c]),double(expected));
                return false;
            }
            ++checked;
        }
        t+=double(hz)/sr;
        if(t>=Modulation::cycle)t-=Modulation::cycle;
    }
    return true;
}
}

int main(){
    int checked=0;
    for(int rate:{8000,44100,48000,96000,192000,384000}) {
        const int count=rate==8000?1400000:96000;
        if(!check<true>(rate,count,checked)||!check<false>(rate,count,checked))return 1;
    }
    std::printf("PASS Bloom and Flux stereo modulation (%d samples)\n",checked);
    return 0;
}
