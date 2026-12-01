#include "CorrectionController.h"
#include <cstdio>
#include <vector>
#include <cstdint>
namespace {
using namespace apex::v3;
constexpr double pi=3.14159265358979323846;
unsigned checks=0,failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
struct Metrics {
    int first=-1, transition=-1;
    unsigned total=0, correct=0, octave=0, missing=0, wrong=0, noise=0, silence=0;
    double maxCorrectError=0;
};
Metrics evaluate(const std::vector<double>& f,double sr,double f1,double f2){
    Metrics m{};
    for(int i=0;i<int(f.size());++i){
        const double t=i/sr;
        const double expected=t<.30?f1:f2;
        const double cents=f[i]>0?1200*std::log2(f[i]/expected):1e9;
        const bool accurate=std::abs(cents)<35.;
        if(t>=.12&&t<.30&&accurate&&m.first<0)m.first=i-int(std::ceil(.12*sr));
        if(t>=.30&&t<.49&&accurate&&m.transition<0)m.transition=i-int(std::ceil(.30*sr));
        if((t>=.20&&t<.30)||(t>=.38&&t<.49)){
            ++m.total;
            if(f[i]<=0)++m.missing;
            else if(accurate){++m.correct;m.maxCorrectError=std::max(m.maxCorrectError,std::abs(cents));}
            else if(std::abs(std::abs(cents)-1200)<50)++m.octave;
            else ++m.wrong;
        }
        if(t>=.56&&t<.63&&f[i]>0)++m.noise;
        if(t>=.72&&f[i]>0)++m.silence;
    }
    return m;
}
void run(double sr,VocalRange range,int shape){
    CorrectionController standard, fast, fragmented;
    check(standard.prepare(sr,AcquisitionProfile::ExperimentalFilteredRangeAware));
    check(fast.prepare(sr,AcquisitionProfile::ExperimentalOctaveAware));
    check(fragmented.prepare(sr,AcquisitionProfile::ExperimentalOctaveAware));
    Controls cfg{};cfg.retuneMs=0;cfg.vocalRange=range;
    check(standard.setControls(cfg));check(fast.setControls(cfg));check(fragmented.setControls(cfg));
    const double f1=range==VocalRange::BaritoneBass?110.:range==VocalRange::Soprano?440.:220.;
    const double f2=f1*std::exp2(7./12);
    const int n=int(sr*.8);
    std::vector<float>x(n);
    std::vector<double>ra(n),rb(n),rc(n),fa(n),fb(n),fc(n);
    double phase=.17;
    std::uint32_t seed=0x849ca4e1u;
    for(int i=0;i<n;++i){
        const double t=i/sr;
        phase+=2*pi*(t<.30?f1:f2)/sr;
        seed=1664525u*seed+1013904223u;
        const double noise=2.*double(seed)/4294967295.-1.;
        double y=0;
        if(t>=.12&&t<.49){
            if(shape==0)y=.32*std::sin(phase)+.10*std::sin(2*phase+.2);
            if(shape==1)y=.24*std::sin(phase)+.15*std::sin(2*phase+.2)+.12*noise;
            if(shape==2)y=.09*std::sin(phase)+.32*std::sin(2*phase+.2)+.12*std::sin(3*phase);
            if(shape==3)y=.025*std::sin(phase)+.32*std::sin(2*phase+.2)+.04*noise;
            if(shape==4)y=.32*std::sin(phase);
            if(shape==5)y=.32*std::sin(phase)+.02*noise;
            y*=std::min({1.,(t-.12)*100,(.49-t)*100});
        }else if(t>=.49&&t<.63)y=.22*noise;
        x[i]=float(y);
    }
    standard.process(x.data(),ra.data(),n,fa.data());
    fast.process(x.data(),rb.data(),n,fb.data());
    const int sizes[]={1,31,64,127,256,511};
    for(int i=0,k=0;i<n;++k){
        const int count=std::min(n-i,sizes[k%6]);
        fragmented.process(x.data()+i,rc.data()+i,count,fc.data()+i);
        i+=count;
    }
    for(int i=0;i<n;++i){
        check(std::isfinite(ra[i])&&std::isfinite(rb[i])&&ra[i]>=.5&&ra[i]<=2&&rb[i]>=.5&&rb[i]<=2);
        check(std::isfinite(fa[i])&&std::isfinite(fb[i])&&fb[i]==fc[i]&&rb[i]==rc[i]);
    }
    const auto a=evaluate(fa,sr,f1,f2),b=evaluate(fb,sr,f1,f2);
    check(a.total>0&&a.total==b.total);
    check(a.silence==0&&b.silence==0);
    if(shape==0||shape==4){
        check(a.first>=0&&b.first>=0&&a.transition>=0&&b.transition>=0);
        check(a.correct==a.total&&b.correct==b.total);
    }
    // Report octave mistakes and missed notes rather than hiding them behind
    // finite output or a stationary clean-tone average.
    std::printf("OctaveAcquisition sr=%.0f range=%u shape=%d total=%u old_correct=%u short_correct=%u old_octave=%u short_octave=%u old_missing=%u short_missing=%u old_wrong=%u short_wrong=%u old_noise=%u short_noise=%u old_onset_ms=%.6f short_onset_ms=%.6f old_change_ms=%.6f short_change_ms=%.6f old_correct_error=%.9g short_correct_error=%.9g\n",
        sr,unsigned(range),shape,a.total,a.correct,b.correct,a.octave,b.octave,a.missing,b.missing,a.wrong,b.wrong,a.noise,b.noise,
        a.first<0?-1.:1000.*a.first/sr,b.first<0?-1.:1000.*b.first/sr,a.transition<0?-1.:1000.*a.transition/sr,b.transition<0?-1.:1000.*b.transition/sr,a.maxCorrectError,b.maxCorrectError);
}
}
int main(){
    for(double sr:{44100.,48000.,96000.})
        for(auto range:{VocalRange::Full,VocalRange::BaritoneBass,VocalRange::AltoTenor,VocalRange::Soprano})
            for(int shape=0;shape<6;++shape)run(sr,range,shape);
    std::printf("Octave acquisition: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}
