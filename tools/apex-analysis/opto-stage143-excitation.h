#pragma once
#include <array>
#include <cmath>
#include <algorithm>
namespace apex::research::stage143 {
struct AlignedExcitation {
    static constexpr int half=64,capacity=256;
    std::array<double,capacity> history{};
    std::array<double,half+1> taps{};
    unsigned next=0;
    void prepare(double fs) noexcept {
        history.fill(0.);next=0;
        constexpr double pi=3.14159265358979323846;
        const double fc=std::min(6500.,.125*fs)/fs;
        double norm=0.;
        for(int k=0;k<=half;++k){
            const double w=.42+.5*std::cos(pi*k/half)+.08*std::cos(2*pi*k/half);
            taps[k]=w*(k==0?2*fc:std::sin(2*pi*fc*k)/(pi*k));
            norm+=(k==0?1.:2.)*taps[k];
        }
        for(auto& v:taps)v/=norm;
    }
    void push(double x) noexcept {history[next]=x;next=(next+1)&(capacity-1);}
    double at(int age) const noexcept {return history[(next-1u-static_cast<unsigned>(age))&(capacity-1)];}
    double aligned(int latency) const noexcept {
        if(latency<half || latency+half>=capacity)return 0.;
        double y=taps[0]*at(latency);
        for(int k=1;k<=half;++k)y+=taps[k]*(at(latency-k)+at(latency+k));
        return y;
    }
};
}
