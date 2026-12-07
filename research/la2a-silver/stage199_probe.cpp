#include "../../My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h"
#include <iostream>
#include <iomanip>
#include <vector>
#include <cmath>
int main() {
    constexpr int rate=48000, n=rate*2, block=512;
    constexpr double pi=3.14159265358979323846;
    for (int level : {-36,-18,-6}) {
        APEX::Compressor::ApexOptoLevelerCore core;
        core.setZeroLatencyMode(true);
        core.prepare(rate);
        APEX::Compressor::OptoParameters p;
        p.peakReduction=25; p.gainDb=14.5;
        core.setParameters(p);
        std::vector<float> l(n),r(n);
        double amplitude=std::pow(10.0,level/20.0);
        for(int i=0;i<n;++i) l[i]=r[i]=float(amplitude*std::sin(2*pi*1000*i/rate));
        for(int i=0;i<n;i+=block) core.process(l.data()+i,r.data()+i,std::min(block,n-i));
        auto magnitude=[&](int h){
            double re=0,im=0;
            for(int i=rate;i<n;++i){
                double phase=2*pi*1000*h*i/rate;
                re+=l[i]*std::cos(phase); im+=l[i]*std::sin(phase);
            }
            return 2*std::hypot(re,im)/rate;
        };
        double f=magnitude(1);
        if(!std::isfinite(f)||f<=0||core.latencySamples()!=0) return 1;
        std::cout<<std::setprecision(10)<<level<<","<<20*std::log10(f/amplitude)<<","<<20*std::log10(magnitude(2)/f)<<","<<20*std::log10(magnitude(3)/f)<<"\n";
    }
}
