// The generated offline experiment must be acoustically absent while OFF,
// including the fixed-clock and silence-resume paths, not just HQ40 startup.
#include "../../Source/TuneLiveCore/ApexTuneLiveDspCore.h"
#include "_generated_research_downshift_dsp.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <vector>
using namespace APEX::TuneLive;
int main() {
    int failures=0,cases=0;
    for(int rate:{44100,48000})for(int channels:{1,2})for(bool mobile:{false,true}) {
        const auto profile=mobile?ShifterProfile::Experimental18ms:ShifterProfile::HighQuality40ms;
        const auto clock=mobile?StudioControlClock::ResearchFixed1ms:StudioControlClock::ApprovedHostChunks;
        DspCore normal;
        APEX::TuneLiveResearch::ResearchCompensatedDspCore twin;
        normal.prepare(rate,512,channels,profile,clock,false,0,4,15,true);
        const auto twinProfile=mobile?APEX::TuneLiveResearch::ShifterProfile::Experimental18ms
            :APEX::TuneLiveResearch::ShifterProfile::HighQuality40ms;
        const auto twinClock=mobile?APEX::TuneLiveResearch::StudioControlClock::ResearchFixed1ms
            :APEX::TuneLiveResearch::StudioControlClock::ApprovedHostChunks;
        twin.prepare(rate,512,channels,twinProfile,twinClock,false,0,4,15,true);
        twin.setResearchCompensationEnabled(false);
        const int samples=rate*2;
        std::vector<float> a(samples),b(samples),ar(samples),br(samples);
        double phase=0;
        for(int i=0;i<samples;++i) {
            const double t=double(i)/rate;
            phase+=6.283185307179586*(t<1?223.85:339.0)/rate;
            const float value=(t>=.4 && t<.8)||(t>=1.3 && t<1.6) ? 0.f
                : float(.24*std::sin(phase)+.07*std::sin(2*phase+.1));
            a[i]=b[i]=value;
            ar[i]=br[i]=float(-value*(1.2+.045*std::sin(t*43.98229715)));
        }
        DspSettings settings;
        settings.correction=settings.wet=1;
        settings.retune=settings.humanize=settings.flexTune=settings.vibratoPreserve=0;
        const std::array<int,7> sizes{1,7,32,64,128,257,521};
        for(int at=0,part=0;at<samples;++part) {
            const int n=std::min(samples-at,sizes[size_t(part)%sizes.size()]);
            float* left[]={a.data()+at,ar.data()+at};
            float* right[]={b.data()+at,br.data()+at};
            normal.process(left,channels,n,settings);
            twin.process(right,channels,n,settings);
            at+=n;
        }
        bool exact=a==b && (channels==1 || ar==br);
        for(float x:a)exact &= std::isfinite(x);
        for(float x:b)exact &= std::isfinite(x);
        ++cases; failures+=!exact;
        std::cout<<"RESEARCH_TWIN_IDENTITY rate="<<rate<<" channels="<<channels
            <<" mobile="<<mobile<<" resume=1 exact="<<exact<<'\n';
    }
    std::cout<<"cases="<<cases<<" failures="<<failures<<'\n';
    return failures?1:0;
}
