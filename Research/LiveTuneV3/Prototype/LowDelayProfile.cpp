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
// Compare the actual native acquisition profile with only the transport changed.
// Diagnostics do not certify subjective quality or fixed host PDC.
void nativeProfileAB(double sr,double base,int block){
    using namespace apex::v3;
    VocalCorrectionPrototype a,b;
    check(a.prepare(sr,TransportProfile::Standard25ms,AcquisitionProfile::ExperimentalRecent10ms));
    check(b.prepare(sr,TransportProfile::Experimental20ms,AcquisitionProfile::ExperimentalRecent10ms));
    constexpr int epochs=6;
    const int segment=int(sr*.16),n=segment*epochs;
    std::vector<float>x(n),y(n),z(n);
    double phase=0;
    for(int i=0;i<n;++i){
        const int event=i/segment;
        const double t=i/sr;
        const double f=base*(event==1?1.5:event==3?.75:event==4?2.:1.)
                           *std::exp2(.025*std::sin(2*pi*5*t));
        phase+=2*pi*f/sr;
        // Short smooth boundaries around the unvoiced interval.
        const int within=i%segment;
        const double edge=std::min(1.,std::min(within,segment-1-within)/(sr*.008));
        const double env=(event==2?0.:((event==1||event==3)?edge:1.));
        const double envelope=env*std::min(1.,std::min(i,n-1-i)/(sr*.008));
        x[i]=float(envelope*(.30*std::sin(phase)+.11*std::sin(2*phase+.3)+.04*std::sin(3*phase+.7)));
    }
    for(int event=0;event<epochs;++event){
        Controls c{};
        c.retuneMs=event==0?20.:event==4?100.:0.;
        c.humanize=event==4?.5:0.;
        c.flexTune=event==5?.25:0.;
        c.mask=event==3?0xAB5:0xFFF;
        check(a.setControls(c));check(b.setControls(c));
        const int end=(event+1)*segment;
        for(int at=event*segment;at<end;){
            const int count=std::min(block,end-at);
            a.process(x.data()+at,y.data()+at,count);
            b.process(x.data()+at,z.data()+at,count);
            at+=count;
        }
    }
    check(a.nominalDelaySamples()==int(std::round(sr*.025)));
    check(b.nominalDelaySamples()==int(std::round(sr*.020)));
    for(int event=0;event<epochs;++event){
        double ea=0,eb=0,peakA=0,peakB=0,stepA=0,stepB=0;
        unsigned overA=0,overB=0;
        for(int i=event*segment;i<(event+1)*segment;++i){
            check(std::isfinite(y[i])&&std::isfinite(z[i]));
            ea+=double(y[i])*y[i];eb+=double(z[i])*z[i];
            peakA=std::max(peakA,std::abs(double(y[i])));
            peakB=std::max(peakB,std::abs(double(z[i])));
            overA+=std::abs(y[i])>1.f;overB+=std::abs(z[i])>1.f;
            if(i>0){
                stepA=std::max(stepA,std::abs(double(y[i])-y[i-1]));
                stepB=std::max(stepB,std::abs(double(z[i])-z[i-1]));
            }
        }
        if(event!=2)check(ea>1e-6&&eb>1e-6);
        std::printf("NativeProfileAB sr=%.0f base=%.0f block=%d event=%d rms25=%.9g rms20=%.9g peak25=%.9g peak20=%.9g step25=%.9g step20=%.9g over25=%u over20=%u\n",
            sr,base,block,event,std::sqrt(ea/segment),std::sqrt(eb/segment),peakA,peakB,stepA,stepB,overA,overB);
    }
}
}
int main(){
    for(double sr:{44100.,48000.,96000.}){
        for(double base:{82.,164.,330.})for(int block:{64,128,256})nativeProfileAB(sr,base,block);
        impulse<apex::v3::VocalCorrectionPrototype>(sr,false);
        impulse<apex::v3::FormantCorrectionPrototype>(sr,true);
        for(double hz:{55.,110.,220.,440.,1000.})
            for(double ratio:{.5,.85,1.,1.17,2.})
                for(bool dynamic:{false,true})run(sr,hz,ratio,dynamic);
    }
    std::printf("LowDelay profile: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}
