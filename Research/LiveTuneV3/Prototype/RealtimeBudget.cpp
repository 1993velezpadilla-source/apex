#include "FormantEnvelope.h"
#include <chrono>
#include <cstdio>
#include <vector>
namespace {
using Clock=std::chrono::steady_clock;
constexpr double pi=3.14159265358979323846;
unsigned checks=0, failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
struct ShifterBench {
    apex::v3::PitchShifter sh;
    double sr=0, hz=0;
    explicit ShifterBench(bool align):sh(align){}
    bool prepare(double rate,double f){sr=rate;hz=f;return sh.prepare(rate);}
    void process(const float* x,float* y,int n){
        for(int i=0;i<n;++i)y[i]=sh.processSample(x[i],1.18,hz*1.03);
    }
};
template<class Engine> struct VocalBench {
    Engine engine;
    bool prepare(double rate,double){
        apex::v3::Controls c{};
        c.retuneMs=0;
        c.mask=1;
        return engine.prepare(rate)&&engine.setControls(c);
    }
    void process(const float* x,float* y,int n){engine.process(x,y,n);}
};
template<class Engine>
void bench(Engine& engine,const char* label,double sr,int block,double hz){
    check(engine.prepare(sr,hz));
    const int warm=int(sr*.25)/block, measured=int(sr*1.5)/block;
    const int n=(warm+measured)*block;
    std::vector<float> input(n),output(n);
    std::vector<double> times(measured);
    double phase=0;
    for(int i=0;i<n;++i){
        phase+=2*pi*hz/sr;
        input[i]=float(.3*std::sin(phase)+.11*std::sin(2*phase+.2)+.07*std::sin(3*phase));
    }
    for(int b=0;b<warm+measured;++b){
        const auto start=Clock::now();
        engine.process(input.data()+b*block,output.data()+b*block,block);
        const auto stop=Clock::now();
        if(b>=warm)times[b-warm]=std::chrono::duration<double,std::micro>(stop-start).count();
    }
    double energy=0,total=0;
    unsigned over=0;
    const double budget=1e6*block/sr;
    for(float v:output){check(std::isfinite(v));energy+=double(v)*v;}
    check(energy>1e-6);
    for(double t:times){total+=t;if(t>budget)++over;}
    std::sort(times.begin(),times.end());
    const auto pct=[&](double q){return times[size_t(std::ceil(q*times.size()))-1];};
    // Timing on a shared runner is diagnostic, never a deterministic CI gate.
    std::printf("Realtime %s sr=%.0f block=%d hz=%.1f n=%d budget_us=%.3f mean_us=%.3f p95_us=%.3f p99_us=%.3f max_us=%.3f over_budget=%u realtime_factor=%.5f\n",label,sr,block,hz,measured,budget,total/measured,pct(.95),pct(.99),times.back(),over,total/(measured*budget));
}
}
int main(){
    for(double sr:{44100.,48000.,96000.})for(int block:{64,128,256}){
        for(double hz:{55.,220.,440.}){
            ShifterBench legacy(false),aligned(true);
            bench(legacy,"splice_legacy",sr,block,hz);
            bench(aligned,"splice_aligned",sr,block,hz);
        }
        VocalBench<apex::v3::VocalCorrectionPrototype> wet;
        VocalBench<apex::v3::FormantCorrectionPrototype> guarded;
        bench(wet,"engine_wet",sr,block,220.);
        bench(guarded,"engine_formant",sr,block,220.);
    }
    std::printf("Realtime benchmark: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}
