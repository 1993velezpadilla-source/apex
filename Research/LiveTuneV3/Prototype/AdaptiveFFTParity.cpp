#include "PitchDetector.h"
#include <chrono>
#include <cstdio>
namespace {
unsigned checks=0, failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
constexpr double pi=3.14159265358979323846;
}
int main(){
    apex::v3::PitchDetector direct(false), fft(true);
    std::array<float,4096> x{};
    double maxCents=0,maxConfidence=0,oldUs=0,newUs=0;
    unsigned voiced=0;
    std::uint32_t rng=12345;
    for(double sr:{44100.,48000.,88200.,96000.}){
        const int n=int(std::ceil(sr*.04));
        fft.prepare(n);
        const double startOld=oldUs,startNew=newUs;
        for(double hz:{55.,73.2,110.,217.31,440.,657.3,997.})
          for(int shape=0;shape<8;++shape)
            for(double low:{55.,80.,130.}){
                double phase=.13;
                for(int i=0;i<n;++i){
                    phase+=2*pi*hz/sr*(shape==3?1+.015*std::sin(2*pi*5*i/sr):1.);
                    rng=1664525u*rng+1013904223u;
                    const double noise=double(rng)/4294967296.-.5;
                    double y=.3*std::sin(phase)+.15*std::sin(2*phase+.2);
                    if(shape==1)y+=.3;
                    if(shape==2)y+=.03*noise;
                    if(shape==4)y*=double(i)/n;
                    if(shape==5)y=.3*noise;
                    if(shape==6)y=.2+1e-5*y;
                    if(shape==7)y=0;
                    x[i]=float(y);
                }
                auto t0=std::chrono::steady_clock::now();
                const auto a=direct.analyze(x.data(),n,sr,low,1000);
                auto t1=std::chrono::steady_clock::now();
                const auto b=fft.analyze(x.data(),n,sr,low,1000,false,.004,true);
                auto t2=std::chrono::steady_clock::now();
                oldUs+=std::chrono::duration<double,std::micro>(t1-t0).count();
                newUs+=std::chrono::duration<double,std::micro>(t2-t1).count();
                check(a.voiced==b.voiced);
                if(a.voiced&&b.voiced){
                    ++voiced;
                    const double cents=std::abs(1200*std::log2(a.hz/b.hz));
                    const double conf=std::abs(a.confidence-b.confidence);
                    maxCents=std::max(maxCents,cents);
                    maxConfidence=std::max(maxConfidence,conf);
                    check(cents<.01);check(conf<1e-6);
                }
            }
        std::printf("AdaptiveFFT sr=%.0f direct_us=%.3f adaptive_us=%.3f speedup=%.4f\n",sr,oldUs-startOld,newUs-startNew,(oldUs-startOld)/(newUs-startNew));
    }
    check(voiced>0);
    std::printf("Adaptive FFT parity: %u checks; %u failures; voiced=%u max_cents=%.9g confidence_diff=%.9g direct_us=%.3f fft_us=%.3f speedup=%.3f\n",checks,failures,voiced,maxCents,maxConfidence,oldUs,newUs,oldUs/newUs);
    return failures!=0;
}
