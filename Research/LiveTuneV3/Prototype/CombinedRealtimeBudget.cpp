#include "FormantEnvelope.h"
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>
#include <cstdint>
namespace {
using namespace apex::v3;
using Clock=std::chrono::steady_clock;
constexpr double pi=3.14159265358979323846;
unsigned checks=0,failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
struct Timing { double mean=0,p99=0,maximum=0; unsigned over=0; };
template<class Engine>
Timing measure(double sr,int block,VocalRange range,bool experimental,bool guarded,const std::vector<float>& x){
    // Allocate the processor and all buffers before measuring callbacks.
    auto engine=std::make_unique<Engine>();
    check(engine->prepare(sr,experimental?TransportProfile::Experimental20ms:TransportProfile::Standard25ms,
        experimental?AcquisitionProfile::ExperimentalOctaveAware:AcquisitionProfile::Standard40ms));
    Controls cfg{};cfg.retuneMs=0;cfg.vocalRange=range;cfg.mask=1;
    check(engine->setControls(cfg));
    const int warm=int(sr*.25)/block, count=int(x.size())/block;
    std::vector<float> y(x.size());
    std::vector<double> times(count-warm);
    for(int k=0;k<count;++k){
        const auto begin=Clock::now();
        engine->process(x.data()+k*block,y.data()+k*block,block);
        const auto end=Clock::now();
        if(k>=warm)times[k-warm]=std::chrono::duration<double,std::micro>(end-begin).count();
    }
    double energy=0,peak=0;
    for(float v:y){check(std::isfinite(v));energy+=double(v)*v;peak=std::max(peak,std::abs(double(v)));}
    check(energy>1e-6);
    if(guarded)check(peak<=.980001);
    Timing result{};
    const double budget=1e6*block/sr;
    for(double t:times){result.mean+=t;if(t>budget)++result.over;}
    result.mean/=times.size();
    std::sort(times.begin(),times.end());
    result.p99=times[size_t(std::ceil(.99*times.size()))-1];
    result.maximum=times.back();
    std::printf("CombinedBudget sr=%.0f block=%d range=%u experimental=%d guarded=%d callbacks=%zu budget_us=%.3f mean_us=%.3f p99_us=%.3f max_us=%.3f over=%u peak=%.9g\n",
        sr,block,unsigned(range),int(experimental),int(guarded),times.size(),budget,result.mean,result.p99,result.maximum,result.over,peak);
    return result;
}
std::vector<float> fixture(double sr,int block,VocalRange range){
    const int n=(int(sr*.25)/block+int(sr*1.5)/block)*block;
    std::vector<float>x(n);
    double phase=.19;
    std::uint32_t seed=0x572a341bu;
    const double base=range==VocalRange::BaritoneBass?82.:range==VocalRange::Soprano?330.:164.;
    for(int i=0;i<n;++i){
        const double t=i/sr;
        const double f=base*(t<.5?1.:t<1.?1.5:2.)*std::exp2(.025*std::sin(2*pi*5*t));
        phase+=2*pi*f/sr;
        seed=1664525u*seed+1013904223u;
        const double noise=2.*double(seed)/4294967295.-1.;
        const bool unvoiced=t>.76&&t<.82;
        const bool weak=t>1.1&&t<1.35;
        const double y=unvoiced?.15*noise:(weak?.025:.28)*std::sin(phase)+.17*std::sin(2*phase+.2)+.05*noise;
        x[i]=float(y);
    }
    return x;
}
}
int main(){
    unsigned oldOver=0,newOver=0;
    for(double sr:{44100.,48000.,96000.})
        for(int block:{64,128,256})
            for(auto range:{VocalRange::Full,VocalRange::BaritoneBass,VocalRange::AltoTenor,VocalRange::Soprano}){
                const auto x=fixture(sr,block,range);
                oldOver+=measure<VocalCorrectionPrototype>(sr,block,range,false,false,x).over;
                newOver+=measure<VocalCorrectionPrototype>(sr,block,range,true,false,x).over;
                oldOver+=measure<FormantCorrectionPrototype>(sr,block,range,false,true,x).over;
                newOver+=measure<FormantCorrectionPrototype>(sr,block,range,true,true,x).over;
            }
    std::printf("Combined realtime: %u checks; %u failures; old_over=%u experimental_over=%u\n",checks,failures,oldOver,newOver);
    return failures!=0;
}
