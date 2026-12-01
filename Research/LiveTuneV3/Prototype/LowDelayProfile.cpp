#include "FormantEnvelope.h"
#include <cstdio>
#include <vector>
namespace {
constexpr double pi=3.14159265358979323846;
unsigned checks=0,failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
using apex::v3::TransportProfile;
template<class Engine>
void impulse(double sr,bool guarded){
    Engine e;
    check(e.prepare(sr,TransportProfile::Experimental20ms));
    const int expected=int(std::round(sr*.020))+(guarded?int(std::round(sr*.002)):0);
    const int n=int(sr*.038);
    std::vector<float>x(n),y(n);
    x[0]=.5f;e.process(x.data(),y.data(),n);
    check(e.nominalDelaySamples()==expected);
    for(int i=0;i<n;++i)check(y[i]==(i==expected?.5f:0.f));
    std::printf("LowDelay impulse sr=%.0f guarded=%d samples=%d ms=%.6f\n",sr,int(guarded),expected,1000.*expected/sr);
}
void run(double sr,double hz,double ratio,bool dynamic){
    apex::v3::PitchShifter standard,experimental;
    check(standard.prepare(sr));
    check(experimental.prepare(sr,TransportProfile::Experimental20ms));
    double phase=0,lo=1e9,hi=0,ea=0,eb=0,pa=0,pb=0,stepA=0,stepB=0;
    unsigned boundary=0,mixed=0;
    for(int i=0;i<int(sr*.8);++i){
        const double t=i/sr;
        const double f=dynamic?hz*(1+.04*std::sin(2*pi*4*t)):hz;
        const double r=dynamic?(t<.3?ratio:t<.5?1./ratio:1.):ratio;
        phase+=2*pi*f/sr;
        const float x=float(.35*std::sin(phase)+.10*std::sin(2*phase+.3));
        apex::v3::DelayObservation o;
        const double a=standard.processSample(x,r,f),b=experimental.processSample(x,r,f,&o);
        check(std::isfinite(a)&&std::isfinite(b));
        if(i>int(sr*.10)){
            if(o.secondaryWeight<1){lo=std::min(lo,o.primary);hi=std::max(hi,o.primary);}
            if(o.secondaryWeight>0){lo=std::min(lo,o.secondary);hi=std::max(hi,o.secondary);}
            if((o.secondaryWeight<1&&(o.primary<=2||o.primary>=8189))||
               (o.secondaryWeight>0&&(o.secondary<=2||o.secondary>=8189)))++boundary;
            if(o.secondaryWeight>0&&o.secondaryWeight<1)++mixed;
            ea+=a*a;eb+=b*b;
            stepA=std::max(stepA,std::abs(a-pa));stepB=std::max(stepB,std::abs(b-pb));
        }
        pa=a;pb=b;
    }
    check(ea>1e-6&&eb>1e-6);
    check(lo>=2&&hi<=8189);
    // Boundary counts and continuity proxies are diagnostics: a failed
    // profile must not be promoted just because finite output passes.
    std::printf("LowDelay sr=%.0f hz=%.0f ratio=%.2f dynamic=%d min_ms=%.6f max_ms=%.6f boundary=%u mixed=%u energy_ratio=%.8f step_ratio=%.8f\n",
        sr,hz,ratio,int(dynamic),1000*lo/sr,1000*hi/sr,boundary,mixed,eb/ea,stepB/std::max(stepA,1e-12));
}
}
int main(){
    for(double sr:{44100.,48000.,96000.}){
        impulse<apex::v3::VocalCorrectionPrototype>(sr,false);
        impulse<apex::v3::FormantCorrectionPrototype>(sr,true);
        for(double hz:{55.,110.,220.,440.,1000.})
            for(double ratio:{.5,.85,1.,1.17,2.})
                for(bool dynamic:{false,true})run(sr,hz,ratio,dynamic);
    }
    std::printf("LowDelay profile: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}
