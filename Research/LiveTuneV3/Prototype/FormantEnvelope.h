#pragma once
#include "PitchShifter.h"
#include "OutputGuard.h"
namespace apex::v3 {
// Independent experimental LPC lattice, no vendor coefficients or code.
// Fixed storage; all reflection coefficients bounded strictly inside unity.
class FormantEnvelope {
    static constexpr int order=16, capacity=4096;
    std::array<float,capacity> history{};
    std::array<double,capacity> window{}, weighted{};
    std::array<double,order+1> k{}, target{}, analysis{}, synthesis{};
    int length=0, hop=0, write=0, filled=0, clock=0;
    double smoothing=0;
    void estimate() noexcept {
        std::array<double,order+1> r{}, a{}, next{};
        // Cache the Hann window at prepare, apply once per sample per frame.
        for(int i=0;i<length;++i) weighted[i]=double(history[(write+i)%length])*window[i];
        for(int lag=0;lag<=order;++lag)
            for(int i=lag;i<length;++i) r[lag]+=weighted[i]*weighted[i-lag];
        if(!std::isfinite(r[0])||r[0]<1e-9){target.fill(0);return;}
        double error=r[0]*1.0001;
        a[0]=1;
        for(int m=1;m<=order;++m){
            double cross=r[m];
            for(int j=1;j<m;++j)cross+=a[j]*r[m-j];
            const double reflection=std::clamp(-cross/std::max(error,r[0]*1e-9),-0.995,0.995);
            target[m]=reflection;
            next=a;
            for(int j=1;j<m;++j)next[j]=a[j]+reflection*a[m-j];
            next[m]=reflection;
            a=next;
            error*=1-reflection*reflection;
        }
    }
public:
    bool prepare(double rate) noexcept {
        if(!std::isfinite(rate)||rate<8000||rate>96000)return false;
        length=int(std::round(rate*0.04));hop=int(std::round(rate*0.02));
        smoothing=-std::expm1(-1/(rate*0.015));
        for(int i=0;i<length;++i)window[i]=0.5-0.5*std::cos(6.283185307179586*i/(length-1));
        weighted.fill(0);
        history.fill(0);k.fill(0);target.fill(0);analysis.fill(0);synthesis.fill(0);
        write=filled=clock=0;return true;
    }
    float residual(float input) noexcept {
        if(!length)return 0;
        const double x=std::isfinite(input)?std::clamp(double(input),-8.,8.):0.;
        history[write]=float(x);write=(write+1)%length;
        if(filled<length){if(++filled==length){estimate();clock=0;}}
        else if(++clock>=hop){estimate();clock=0;}
        for(int j=1;j<=order;++j)k[j]+=smoothing*(target[j]-k[j]);
        double f=x;
        auto next=analysis;next[0]=x;
        for(int j=1;j<=order;++j){
            const double old=f;
            f+=k[j]*analysis[j-1];
            next[j]=analysis[j-1]+k[j]*old;
        }
        analysis=next;
        return float(f);
    }
    float reconstruct(float excitation) noexcept {
        if(!length)return 0;
        double f=std::isfinite(excitation)?excitation:0;
        auto next=synthesis;
        for(int j=order;j>=1;--j){
            f-=k[j]*synthesis[j-1];
            next[j]=synthesis[j-1]+k[j]*f;
        }
        next[0]=f;
        // Explicit fault containment for changing estimates and extreme input.
        if(!std::isfinite(f)||std::abs(f)>32){synthesis.fill(0);return 0;}
        synthesis=next;
        return float(f);
    }
};
// Opt-in research path; leave the existing prototype unchanged.
// Coefficients follow current input, not the exact variable delay of the shifter.
// Therefore time-varying formant preservation remains experimental.
class FormantCorrectionPrototype {
    CorrectionController controller;
    PitchShifter shifter;
    FormantEnvelope envelope;
    OutputGuard guard;
    bool ready=false;
public:
    bool prepare(double rate,TransportProfile profile=TransportProfile::Standard25ms,
                 AcquisitionProfile acquisition=AcquisitionProfile::Standard40ms) noexcept {
        ready=controller.prepare(rate,acquisition)&&shifter.prepare(rate,profile)&&envelope.prepare(rate)&&guard.prepare(rate);
        return ready;
    }
    bool setControls(Controls c) noexcept{return controller.setControls(c);}
    int nominalDelaySamples() const noexcept{return shifter.nominalDelaySamples()+guard.delaySamples();}
    void process(const float* input,float* output,int n) noexcept{
        if(!ready||!input||!output||n<=0)return;
        for(int i=0;i<n;++i){
            const float x=input[i];double ratio=1,hz=0;
            controller.process(&x,&ratio,1,&hz);
            output[i]=guard.processSample(envelope.reconstruct(shifter.processSample(envelope.residual(x),ratio,hz)));
        }
    }
};
}
