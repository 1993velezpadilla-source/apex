// Standalone JUCE integration test. Link the APEX Theme translation unit.
// Compare the actual Flux processor with a single-sample reference, including
// block tails, feedback state, parameter automation and both kinds of bypass.
#include "../../My DAW/DAW_Core/Source/EssentialFX/ApexEssentialProcessors.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
using namespace APEX::EssentialFX;

bool check(int rate) {
    constexpr int sizes[]{1, 15, 16, 17, 63, 128, 255, 256, 448, 512};
    Processor<Kind::Flanger> effect;
    effect.setRateAndBufferSizeDetails(rate,512);
    effect.prepareToPlay(rate,512);
    Modulation reference;
    reference.prepare(rate);
    const auto& controls=profile(Kind::Flanger).control;
    auto read=[&](int i) {return effect.parameters().getRawParameterValue(controls[i].id)->load();};
    Ramp ramps[6], enabled;
    for(int i=0;i<6;++i) ramps[i].prepare(rate,read(i));
    enabled.prepare(rate,1.f,.005);
    std::uint32_t seed=192;
    auto sample=[&]() {seed=1664525u*seed+1013904223u;return float(seed>>8)*0x1p-24f-.5f;};
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> block(2,512);
    for(int b=0;b<240;++b) {
        if(b%24==0) effect.setCurrentProgram(b/24);
        const bool hostBypass=b%41<3, bypass=b%53<6;
        effect.getBypassParameter()->setValueNotifyingHost(bypass?1.f:0.f);
        enabled.set(hostBypass||bypass?0.f:1.f);
        for(int i=0;i<6;++i) ramps[i].set(read(i));
        const int n=sizes[b%10];
        block.setSize(2,n,false,false,true);
        float expected[2][512], inputPeak=0,outputPeak=0;
        double ll=0,rr=0,lr=0,ss=0;
        for(int k=0;k<n;++k) {
            const float dryL=sample(), dryR=sample();
            block.setSample(0,k,dryL);block.setSample(1,k,dryR);
            float l=dryL,r=dryR,v[6];
            for(int i=0;i<6;++i) v[i]=ramps[i].next();
            reference.tick(l,r,false,v[0],v[1],v[2],v[3],v[4]);
            const float active=enabled.next();
            const float gain=std::abs(v[5])<1.e-6f?1.f:std::pow(10.f,v[5]*.05f);
            l=dryL+active*(l*gain-dryL);r=dryR+active*(r*gain-dryR);
            expected[0][k]=l;expected[1][k]=r;
            inputPeak=std::max(inputPeak,std::max(std::abs(dryL),std::abs(dryR)));
            outputPeak=std::max(outputPeak,std::max(std::abs(l),std::abs(r)));
            ll+=double(l)*l;rr+=double(r)*r;lr+=double(l)*r;ss+=double(l-r)*(l-r)*.25;
        }
        if(hostBypass) effect.processBlockBypassed(block,midi);
        else effect.processBlock(block,midi);
        const auto meter=effect.meter();
        const float correlation=float(ll*rr>1e-20?std::clamp(lr/std::sqrt(ll*rr),-1.,1.):1.);
        if(std::memcmp(expected[0],block.getReadPointer(0),sizeof(float)*n)
           ||std::memcmp(expected[1],block.getReadPointer(1),sizeof(float)*n)
           ||meter.input!=inputPeak||meter.output!=outputPeak||meter.correlation!=correlation
           ||meter.side!=float(std::sqrt(ss/n))||meter.repairs!=0||meter.sequence!=std::uint32_t(b+1)) {
            std::fprintf(stderr,"Flux mismatch at %d Hz, block %d, %d samples\n",rate,b,n);
            return false;
        }
    }
    effect.releaseResources();
    return true;
}
}

int main() {
    juce::ScopedJuceInitialiser_GUI init;
    juce::ScopedNoDenormals guard;
    for(int rate:{8000,44100,48000,96000,192000})
        if(!check(rate)) return 1;
    std::puts("PASS Flux sample and meter parity across 1200 blocks");
}
