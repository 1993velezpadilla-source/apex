#include "../../Source/TuneLiveCore/ApexTuneLiveDspCore.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

using namespace APEX::TuneLive;
struct Result { int unvoiced=0, observed=0; double peak=0, step=0; };
static Result render(bool changing) {
    constexpr int rate=48000, count=rate*3, block=64;
    constexpr double tau=6.283185307179586;
    std::vector<float> left(count), right(count);
    for(int i=0;i<count;++i) {
        const double phase=tau*223.85*i/rate;
        left[i]=float(.24*std::sin(phase)+.065*std::sin(2*phase+.1));
        const double gain=changing ? 1.2+.045*std::sin(tau*7*i/rate) : 1.3;
        right[i]=float(-gain*left[i]);
    }
    DspCore core; core.prepare(rate,block,2);
    DspSettings settings;
    settings.correction=settings.wet=1;
    settings.retune=settings.humanize=settings.flexTune=settings.vibratoPreserve=0;
    Result result; double previous=0;
    for(int at=0;at<count;at+=block) {
        float* data[]={left.data()+at,right.data()+at};
        core.process(data,2,block,settings);
        if(at>=rate/2) {
            ++result.observed;
            result.unvoiced += core.frequencyHz()<=0;
        }
        for(int i=0;i<block;++i) {
            result.peak=std::max(result.peak,std::abs(double(left[at+i])));
            result.step=std::max(result.step,std::abs(left[at+i]-previous));
            previous=left[at+i];
        }
    }
    return result;
}
int main() {
    const auto stable=render(false), changing=render(true);
    std::cout<<"STEREO_HANDOFF stable_unvoiced="<<stable.unvoiced
        <<" changing_unvoiced="<<changing.unvoiced<<" observed="<<changing.observed
        <<" stable_step="<<stable.step<<" changing_step="<<changing.step<<'\n';
    const bool pass=changing.unvoiced<=stable.unvoiced+2 && changing.peak<1
        && changing.step<=stable.step*1.5;
    std::cout<<(pass?"PASS":"FAIL")<<" stable pitch on opposite-polarity stereo level crossings\n";
    return pass?0:1;
}
