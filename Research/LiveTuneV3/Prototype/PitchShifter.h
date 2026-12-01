#pragma once
#include "CorrectionController.h"

namespace apex::v3 {
// Original experimental pitch-synchronous delay-splice processor.
// Mono, fully wet output, variable effective delay; not production PDC.
// No heap allocations. Caller serializes configuration and audio processing.
class PitchShifter {
    static constexpr int capacity=8192;
    std::array<float,capacity> history{};
    int write=0, nominal=0, fadePos=0, fadeLength=0;
    double sr=0, delay=0, other=0, period=0;
    float sample(int back) const noexcept {
        return history[(write+capacity-back)%capacity];
    }
    double read(double d) const noexcept {
        d=std::clamp(d,2.0,double(capacity-3));
        const int k=int(d);
        const double x=d-k;
        const double a=sample(k-1), b=sample(k), c=sample(k+1), e=sample(k+2);
        // Cubic Lagrange interpolation, integer positions are exact.
        return -a*x*(x-1)*(x-2)/6
               +b*(x+1)*(x-1)*(x-2)/2
               -c*(x+1)*x*(x-2)/2
               +e*(x+1)*x*(x-1)/6;
    }
public:
    bool prepare(double rate) noexcept {
        if(!std::isfinite(rate)||rate<8000||rate>96000) return false;
        sr=rate; nominal=int(std::round(sr*0.025));
        delay=other=nominal; period=sr/220;
        write=fadePos=fadeLength=0; history.fill(0);
        return true;
    }
    int nominalDelaySamples() const noexcept { return nominal; }
    float processSample(float input,double ratio,double hz) noexcept {
        if(sr==0) return 0;
        history[write]=std::isfinite(input)?input:0;
        if(std::isfinite(hz)&&hz>=55*0.995&&hz<=1000*1.005)
            period=sr/std::clamp(hz,55.0,1000.0);
        const double r=std::isfinite(ratio)?std::clamp(ratio,0.5,2.0):1.0;
        const double drift=1-r;
        if(fadeLength==0 && ((delay<nominal-period*0.5 && drift<0)
                         ||(delay>nominal+period*0.5 && drift>0))) {
            other=delay+(drift<0?period:-period);
            fadeLength=std::max(8,int(std::round(period*0.5)));
            fadePos=0;
        }
        double y=read(delay);
        if(fadeLength>0) {
            const double t=double(fadePos)/double(fadeLength-1);
            // Complementary raised-cosine weights; no undelayed dry path.
            const double w=0.5-0.5*std::cos(3.14159265358979323846*t);
            y+=(read(other)-y)*w;
            other+=drift;
            if(++fadePos==fadeLength){
                delay=other; fadeLength=fadePos=0;
            } else delay+=drift;
        } else delay+=drift;
        delay=std::clamp(delay,2.0,double(capacity-3));
        other=std::clamp(other,2.0,double(capacity-3));
        write=(write+1)%capacity;
        return std::isfinite(y)?float(std::clamp(y,-double(std::numeric_limits<float>::max()),double(std::numeric_limits<float>::max()))):0;
    }
};
class VocalCorrectionPrototype {
    CorrectionController controller;
    PitchShifter shifter;
    bool ready=false;
public:
    bool prepare(double rate) noexcept {
        if(!controller.prepare(rate)) return false;
        ready=shifter.prepare(rate);
        return ready;
    }
    bool setControls(Controls c) noexcept { return controller.setControls(c); }
    int nominalDelaySamples() const noexcept { return shifter.nominalDelaySamples(); }
    // Supports identical input/output buffers, not partially overlapping ranges.
    void process(const float* input,float* output,int n) noexcept {
        if(!ready||!input||!output||n<=0)return;
        std::array<double,256> ratios{}, pitches{};
        for(int offset=0;offset<n;){
            const int count=std::min(256,n-offset);
            controller.process(input+offset,ratios.data(),count,pitches.data());
            for(int i=0;i<count;++i)
                output[offset+i]=shifter.processSample(input[offset+i],ratios[i],pitches[i]);
            offset+=count;
        }
    }
};
}
