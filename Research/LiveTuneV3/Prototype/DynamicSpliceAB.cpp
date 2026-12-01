#include "PitchShifter.h"
#include <cstdio>
#include <vector>
#include <cstdint>
namespace {
constexpr double pi=3.14159265358979323846;
unsigned checks=0, failures=0;
void check(bool pass){++checks;if(!pass)++failures;}
struct Metrics {
    double peak=0, step=0, curvature=0, curvatureEnergy=0, energy=0, tail=0;
    unsigned count=0;
    void add(double v,double previous,double before,bool voiced,bool silent){
        peak=std::max(peak,std::abs(v));
        if(voiced){
            step=std::max(step,std::abs(v-previous));
            const double d=v-2*previous+before;
            curvature=std::max(curvature,std::abs(d));
            curvatureEnergy+=d*d;energy+=v*v;++count;
        }
        if(silent)tail=std::max(tail,std::abs(v));
    }
};
void run(double sr,int shape,double bias){
    apex::v3::PitchShifter legacy(false), aligned;
    check(legacy.prepare(sr));check(aligned.prepare(sr));
    Metrics a{},b{};
    double phase=0, pa=0, ppa=0, pb=0, ppb=0;
    std::uint32_t rng=0x91ac1234u;
    for(int i=0;i<int(sr*1.65);++i){
        const double t=i/sr;
        const double f=shape==0? sr/ (sr/217.31+0.37)
             :shape==1? 220*std::exp2(.05*std::sin(2*pi*5.2*t))
             : t<.55? 118+190*t/.55 : 308-140*std::min(1.,(t-.55)/.75);
        phase+=2*pi*f/sr;
        const double envelope=t<.10||t>=1.25?0:std::min({1.,(t-.10)*40,(1.25-t)*40});
        const double a2=.18+.10*std::sin(2*pi*2.3*t);
        const double a3=.09+.04*std::cos(2*pi*3.7*t);
        const bool noise=t>=.70&&t<.78&&shape==2;
        rng=1664525u*rng+1013904223u;
        const double random=2.*double(rng)/4294967295.-1.;
        const float x=float(envelope*(noise?.22*random:.31*std::sin(phase)+a2*std::sin(2*phase+.2)+a3*std::sin(3*phase-.4)));
        const double ratio=t<.40?.85:t<.90?1.17:.94;
        const double hz=noise?0:f*(1+bias);
        const double u=legacy.processSample(x,ratio,hz);
        const double v=aligned.processSample(x,ratio,hz);
        check(std::isfinite(u)&&std::isfinite(v));
        // Exclude edges and noise segment from voiced curvature diagnostics.
        const bool voiced=(t>.20&&t<.35)||(t>.48&&t<.65)||(t>1.0&&t<1.15);
        a.add(u,pa,ppa,voiced,t>1.60);
        b.add(v,pb,ppb,voiced,t>1.60);
        ppa=pa;pa=u;ppb=pb;pb=v;
    }
    check(a.count==b.count&&a.count>0);
    check(a.energy>1e-6&&b.energy>1e-6);
    check(a.peak<1&&b.peak<1);
    check(a.tail==0&&b.tail==0);
    // These diagnostic proxies are not an audible click or chorus threshold.
    std::printf("Dynamic sr=%.0f shape=%d bias=%+.3f legacy_step=%.9g aligned_step=%.9g legacy_curvature=%.9g aligned_curvature=%.9g legacy_curvature_rms=%.9g aligned_curvature_rms=%.9g energy_ratio=%.9g\n",sr,shape,bias,a.step,b.step,a.curvature,b.curvature,std::sqrt(a.curvatureEnergy/a.count),std::sqrt(b.curvatureEnergy/b.count),b.energy/a.energy);
}
}
int main(){
    for(double sr:{44100.,48000.,96000.})
        for(int shape=0;shape<3;++shape)
            for(double bias:{-.03,0.,.03})run(sr,shape,bias);
    std::printf("Dynamic splice A/B: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}
