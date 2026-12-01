#include "FormantEnvelope.h"
#include <vector>
#include <cstdio>
#include <limits>
int main(){
    unsigned checks=0,failures=0;
    auto check=[&](bool ok){++checks;if(!ok)++failures;};
    double maxPeak=0,maxGainStep=0,minGain=1;
    constexpr double pi=3.14159265358979323846;
    for(double sr:{8000.,44100.,48000.,96000.}){
        apex::v3::OutputGuard g;
        check(g.prepare(sr));
        const int delay=g.delaySamples(),n=int(sr*0.6);
        check(delay==int(std::round(sr*0.002)));
        std::vector<float>x(n);
        for(int i=0;i<n;++i){
            x[i]=float(0.4*std::sin(2*pi*230*i/sr));
            float y=g.processSample(x[i]);
            check(y==(i>=delay?x[i-delay]:0.f));
        }
        check(g.prepare(sr));
        double previous=1;
        for(int i=0;i<n;++i){
            float input=float(0.7*std::sin(2*pi*220*i/sr));
            if(i>n/8&&i<n/3)input*=4;
            if(i==n/2)input=32;
            if(i==n/2+1)input=-32;
            if(i==n/2+2)input=std::numeric_limits<float>::quiet_NaN();
            const float y=g.processSample(input);
            const double gain=g.currentGain(),step=std::abs(gain-previous);
            maxPeak=std::max(maxPeak,std::abs(double(y)));
            maxGainStep=std::max(maxGainStep,step);
            minGain=std::min(minGain,gain);
            check(std::isfinite(y)&&std::abs(y)<=0.980001);
            check(gain>0&&gain<=1);
            check(step<=1./delay+1e-12);
            previous=gain;
        }
        for(int i=0;i<int(sr*0.6);++i)g.processSample(0);
        check(g.currentGain()>0.999);
        check(g.processSample(0)==0);
        check(g.prepare(sr));
        for(int i=0;i<delay+10;++i)check(g.processSample(0)==0);
    }
    double integratedPeak=0;
    for(double sr:{44100.,48000.}){
        const int n=int(sr*0.8);
        std::vector<float>x(n),a(n),b(n);
        // Resonant pulse train and deliberate voiced/unvoiced/level transitions.
        const double pole=std::exp(-pi*100/sr),c=2*pole*std::cos(2*pi*1000/sr);
        double phase=0,s1=0,s2=0;
        std::uint32_t rng=1234567;
        for(int i=0;i<n;++i){
            phase+=100/sr;double impulse=0;
            if(phase>=1){phase-=1;impulse=0.025;}
            const double y=impulse+c*s1-pole*pole*s2;s2=s1;s1=y;
            rng=rng*1664525U+1013904223U;
            x[i]=i<n/4?float(y):i<n/2?float(2*y):i<3*n/4?float(double(rng)/4294967296.-0.5):0.f;
        }
        apex::v3::FormantCorrectionPrototype p,q;
        check(p.prepare(sr));check(q.prepare(sr));
        check(p.nominalDelaySamples()==int(std::round(sr*0.025))+int(std::round(sr*0.002)));
        check(p.setControls({440,5,0,0,1}));check(q.setControls({440,5,0,0,1}));
        p.process(x.data(),a.data(),n);
        const int blocks[]={1,17,64,127,256,511,1024};
        for(int i=0,j=0;i<n;++j){const int k=std::min(blocks[j%7],n-i);q.process(x.data()+i,b.data()+i,k);i+=k;}
        for(int i=0;i<n;++i){
            integratedPeak=std::max(integratedPeak,std::abs(double(a[i])));
            check(std::isfinite(a[i])&&std::abs(a[i])<=0.980001);
            check(a[i]==b[i]);
        }
        check(p.prepare(sr));
        std::fill(x.begin(),x.end(),0.f);
        p.process(x.data(),a.data(),n);
        for(float z:a)check(z==0);
    }
    std::printf("%u checks; %u failures; sample peak %.8f; integrated peak %.8f; max gain step %.8f; min gain %.8f\n",checks,failures,maxPeak,integratedPeak,maxGainStep,minGain);
    return failures!=0;
}
