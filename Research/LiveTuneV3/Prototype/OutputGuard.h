#pragma once
#include <array>
#include <algorithm>
#include <cmath>
namespace apex::v3 {
// Independent experimental sample-peak limiter. No hard clipping, fixed memory.
// A 2 ms lookahead schedules linear gain attacks; release is exponential.
// Not a true-peak limiter. The lookahead adds latency.
class OutputGuard {
    static constexpr int capacity=193;
    static constexpr double ceiling=0.98;
    std::array<float,capacity> samples{};
    std::array<double,capacity> required{};
    int delay=0, size=0, pos=0;
    double gain=1, release=0;
public:
    bool prepare(double rate) noexcept {
        if(!std::isfinite(rate)||rate<8000||rate>96000)return false;
        delay=std::max(1,int(std::round(rate*0.002)));
        size=delay+1;pos=0;gain=1;
        release=-std::expm1(-1/(rate*0.05));
        samples.fill(0);required.fill(1);
        return true;
    }
    int delaySamples() const noexcept{return delay;}
    double currentGain() const noexcept{return gain;}
    float processSample(float input) noexcept {
        if(!size)return 0;
        const float x=std::isfinite(input)?input:0.f;
        samples[pos]=x;
        const double peak=std::abs(double(x));
        required[pos]=peak>ceiling?ceiling/peak:1.;
        const int oldest=(pos+1)%size;
        // At age=0 an incoming constraint has no effect; at age=delay
        // its required gain is fully applied to its own delayed sample.
        double allowed=1.;
        int index=oldest;
        for(int age=delay;age>0;--age){
            if(required[index]<1.)
                allowed=std::min(allowed,1.-(1.-required[index])*double(age)/delay);
            if(++index==size)index=0;
        }
        gain=std::min(allowed,gain+release*(1.-gain));
        const float output=float(double(samples[oldest])*gain);
        pos=oldest;
        return output;
    }
};
}
