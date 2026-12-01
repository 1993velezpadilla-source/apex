#include "FormantEnvelope.h"
#include <cstdio>
#include <vector>
#include <cstdint>
namespace {
constexpr double pi=3.14159265358979323846;
unsigned checks=0,failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
using apex::v3::TransportProfile;
struct Results { unsigned boundary=0; double minimum=8192,maximum=0,step=0; };
Results stress(double sr,TransportProfile profile,int pattern){
    apex::v3::PitchShifter observed, plain;
    check(observed.prepare(sr,profile));check(plain.prepare(sr,profile));
    double phase=0,prev=0;
    Results m{};
    std::uint32_t rng=0x7621ab83u;
    double heldHz=55,heldRatio=1.;
    const int n=int(sr*1.4), epoch=std::max(1,int(sr*.007));
    for(int i=0;i<n;++i){
        if(i%epoch==0){
            const int k=i/epoch;
            rng=1664525u*rng+1013904223u;
            constexpr double frequencies[]={55,82,220,440,997};
            constexpr double ratios[]={.5,.85,1.,1.17,2.};
            heldHz=pattern==0?(k%2?55.:997.):frequencies[(rng>>16)%5];
            heldRatio=pattern==0?(k%4<2?2.:.5):ratios[(rng>>24)%5];
        }
        phase+=2*pi*heldHz/sr;
        const double t=i/sr;
        const bool quiet=t>.7&&t<.8;
        const float x=quiet?0.f:float(.30*std::sin(phase)+.10*std::sin(2*phase+.2));
        const double estimate=pattern==2&&((i/epoch)%7==0)?0.:heldHz;
        apex::v3::DelayObservation o;
        const float y=observed.processSample(x,heldRatio,estimate,&o);
        const float z=plain.processSample(x,heldRatio,estimate);
        check(std::isfinite(y)&&y==z);
        check(o.primary>=2&&o.primary<=8189&&o.secondary>=2&&o.secondary<=8189);
        check(o.secondaryWeight>=0&&o.secondaryWeight<=1);
        if(i>int(.1*sr)){
            if(o.secondaryWeight<1){m.minimum=std::min(m.minimum,o.primary);m.maximum=std::max(m.maximum,o.primary);}
            if(o.secondaryWeight>0){m.minimum=std::min(m.minimum,o.secondary);m.maximum=std::max(m.maximum,o.secondary);}
            if((o.secondaryWeight<1&&(o.primary<=2||o.primary>=8189))||
               (o.secondaryWeight>0&&(o.secondary<=2||o.secondary>=8189)))++m.boundary;
            m.step=std::max(m.step,std::abs(double(y)-prev));
        }
        prev=y;
    }
    // Boundary hits are reported, not suppressed by a generous numerical gate.
    std::printf("TransportStress sr=%.0f profile_ms=%d pattern=%d min_ms=%.9f max_ms=%.9f boundary=%u max_step=%.9g\n",sr,profile==TransportProfile::Standard25ms?25:20,pattern,1000*m.minimum/sr,1000*m.maximum/sr,m.boundary,m.step);
    return m;
}
template<class Engine>
void partition(double sr){
    Engine a,b;
    check(a.prepare(sr,TransportProfile::Experimental20ms));
    check(b.prepare(sr,TransportProfile::Experimental20ms));
    apex::v3::Controls c{};
    c.retuneMs=0;c.mask=1;
    check(a.setControls(c));check(b.setControls(c));
    const int n=int(sr*.9);
    std::vector<float>x(n),y(n),z(n);
    double phase=0;
    for(int i=0;i<n;++i){
        const double t=i/sr;
        const double hz=t<.2?82.:t<.4?440.:t<.6?110.:330.;
        phase+=2*pi*hz/sr;
        x[i]=float(.3*std::sin(phase)+.13*std::sin(2*phase));
    }
    a.process(x.data(),y.data(),n);
    const int sizes[]={1,31,64,127,256,511};
    for(int i=0,k=0;i<n;++k){
        const int count=std::min(n-i,sizes[k%6]);
        b.process(x.data()+i,z.data()+i,count);i+=count;
    }
    for(int i=0;i<n;++i)check(std::isfinite(y[i])&&y[i]==z[i]);
    // Failed reconfiguration must not process against inconsistent old state.
    check(!b.prepare(0,TransportProfile::Experimental20ms));
    float in=.25f,out=.125f;
    b.process(&in,&out,1);
    check(out==.125f);
    check(b.prepare(sr,TransportProfile::Experimental20ms));
    out=.125f;b.process(&in,&out,1);check(out==0.f);
}
}
int main(){
    unsigned standardBoundary=0,lowBoundary=0;
    for(double sr:{44100.,48000.,96000.}){
        for(int pattern=0;pattern<3;++pattern){
            standardBoundary+=stress(sr,TransportProfile::Standard25ms,pattern).boundary;
            lowBoundary+=stress(sr,TransportProfile::Experimental20ms,pattern).boundary;
        }
        partition<apex::v3::VocalCorrectionPrototype>(sr);
        partition<apex::v3::FormantCorrectionPrototype>(sr);
    }
    std::printf("Transport discontinuities: %u checks; %u failures; standard_boundary=%u low_boundary=%u\n",checks,failures,standardBoundary,lowBoundary);
    return failures!=0;
}
