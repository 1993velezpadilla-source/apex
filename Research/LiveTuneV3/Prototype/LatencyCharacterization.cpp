#include "FormantEnvelope.h"
#include <cstdio>
#include <vector>
namespace {
constexpr double pi=3.14159265358979323846;
unsigned checks=0,failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
template<class Engine>
void impulse(double sr,const char* label,int expected){
    Engine e;
    check(e.prepare(sr));
    const int n=int(sr*.038);
    std::vector<float>x(n),y(n);
    x[0]=.5f;
    e.process(x.data(),y.data(),n);
    int first=-1,peakAt=-1;
    double peak=0;
    for(int i=0;i<n;++i){
        check(std::isfinite(y[i]));
        if(first<0&&std::abs(y[i])>1e-7)first=i;
        if(std::abs(y[i])>peak){peak=std::abs(y[i]);peakAt=i;}
    }
    check(first==expected);check(peakAt==expected);
    check(e.nominalDelaySamples()==expected);
    check(std::abs(peak-.5)<1e-6);
    std::printf("Impulse sr=%.0f path=%s first=%d peak=%d ms=%.6f\n",sr,label,first,peakAt,1000.*first/sr);
}
void taps(double sr,double hz,double ratio){
    apex::v3::PitchShifter sh;
    check(sh.prepare(sr));
    double lo=1e9,hi=0,weightedLo=1e9,weightedHi=0;
    unsigned mixed=0,clamped=0;
    for(int i=0;i<int(sr*.6);++i){
        const float x=float(.4*std::sin(2*pi*hz*i/sr));
        apex::v3::DelayObservation o;
        const auto v=sh.processSample(x,ratio,hz,&o);
        check(std::isfinite(v));
        check(o.primary>=2&&o.primary<=8189&&o.secondary>=2&&o.secondary<=8189);
        check(o.secondaryWeight>=0&&o.secondaryWeight<=1);
        if(i<int(sr*.1))continue;
        if(o.secondaryWeight<1){lo=std::min(lo,o.primary);hi=std::max(hi,o.primary);}
        if(o.secondaryWeight>0){lo=std::min(lo,o.secondary);hi=std::max(hi,o.secondary);}
        if(o.secondaryWeight>0&&o.secondaryWeight<1)++mixed;
        if((o.secondaryWeight<1&&(o.primary<=2||o.primary>=8189))||
           (o.secondaryWeight>0&&(o.secondary<=2||o.secondary>=8189)))++clamped;
        const double weighted=o.primary+(o.secondary-o.primary)*o.secondaryWeight;
        weightedLo=std::min(weightedLo,weighted);weightedHi=std::max(weightedHi,weighted);
    }
    check(lo<=hi);check(weightedLo<=weightedHi);
    if(ratio==1){check(lo==sh.nominalDelaySamples());check(hi==lo);check(mixed==0);}
    std::printf("TapDelay sr=%.0f hz=%.0f ratio=%.2f min_ms=%.6f max_ms=%.6f weighted_min_ms=%.6f weighted_max_ms=%.6f mixed=%u boundary_centers=%u\n",sr,hz,ratio,1000*lo/sr,1000*hi/sr,1000*weightedLo/sr,1000*weightedHi/sr,mixed,clamped);
}
void acquisition(double sr,double retune){
    apex::v3::CorrectionController c;
    check(c.prepare(sr));
    apex::v3::Controls settings{};
    settings.retuneMs=retune;
    check(c.setControls(settings));
    const double hz=440*std::exp2(20./1200);
    const double targetLog=std::log2(440/hz);
    int first=-1,settled=-1;
    for(int i=0;i<int(sr*.8);++i){
        const float x=float(.4*std::sin(2*pi*hz*i/sr));
        double r=1,f=0;
        c.process(&x,&r,1,&f);
        check(std::isfinite(r)&&r>0);
        if(first<0&&f>0)first=i;
        if(settled<0&&std::abs(std::log2(r)-targetLog)<=.1*std::abs(targetLog))settled=i;
    }
    check(first==c.analysisWindow()-1);
    check(settled>=first);
    std::printf("Acquisition sr=%.0f retune_ms=%.0f first_ms=%.6f ratio90_ms=%.6f post_detection_ms=%.6f\n",sr,retune,1000.*(first+1)/sr,1000.*(settled+1)/sr,1000.*(settled-first)/sr);
}
}
int main(){
    for(double sr:{44100.,48000.,96000.}){
        const int base=int(std::round(sr*.025));
        impulse<apex::v3::VocalCorrectionPrototype>(sr,"wet",base);
        impulse<apex::v3::FormantCorrectionPrototype>(sr,"formant",base+int(std::round(sr*.002)));
        for(double hz:{55.,110.,220.,440.,1000.})
            for(double ratio:{.5,.85,1.,1.17,2.})taps(sr,hz,ratio);
        for(double retune:{0.,20.,100.})acquisition(sr,retune);
    }
    std::printf("Latency characterization: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}
