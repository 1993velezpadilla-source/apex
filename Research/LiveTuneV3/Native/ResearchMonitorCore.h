#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "ApexLiveTuneV3ResearchProcessor.h"
#include <atomic>

namespace apex::v3::native {
class Monitor final : public juce::AudioIODeviceCallback {
public:
    explicit Monitor(Processor& processor):p(processor){}
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override{
        armed.store(false,std::memory_order_release);
        ready.store(false,std::memory_order_release);
        if(!device)return;
        const auto rate=device->getCurrentSampleRate();
        if(!std::isfinite(rate)||rate<8000||rate>96000)return;
        p.prepareToPlay(rate,std::max(1,device->getCurrentBufferSizeSamples()));
        ready.store(true,std::memory_order_release);
        gain=0;
        rampStep=.35f/float(std::max(1,int(std::round(rate*.010))));
    }
    void audioDeviceStopped() override{
        armed.store(false,std::memory_order_release);
        ready.store(false,std::memory_order_release);
        p.releaseResources();
    }
    bool arm() noexcept{
        if(!ready.load(std::memory_order_acquire))return false;
        armed.store(true,std::memory_order_release);
        return true;
    }
    void disarm() noexcept{armed.store(false,std::memory_order_release);}
    bool isArmed() const noexcept{return armed.load(std::memory_order_acquire);}
    void audioDeviceIOCallbackWithContext(const float* const* input,int inChannels,
        float* const* output,int outChannels,int n,const juce::AudioIODeviceCallbackContext&) override{
        if(n<=0)return;
        if(output)for(int c=0;c<outChannels;++c)if(output[c])std::fill_n(output[c],n,0.f);
        if(!isArmed()||!ready.load(std::memory_order_acquire)||!input||!output||outChannels<1)return;
        const float* mic=nullptr;
        for(int c=0;c<inChannels&&!mic;++c)mic=input[c];
        if(!mic)return;
        juce::ScopedNoDenormals noDenormals;
        for(int offset=0;offset<n;){
            const int count=std::min(256,n-offset);
            // Capacity allocated before callback registration; never grow.
            scratch.setSize(1,count,false,false,true);
            float* x=scratch.getWritePointer(0);
            for(int i=0;i<count;++i)x[i]=std::isfinite(mic[offset+i])?std::clamp(mic[offset+i],-1.f,1.f):0.f;
            p.processBlock(scratch,midi);
            for(int i=0;i<count;++i){
                gain=std::min(.35f,gain+rampStep);
                const float sample=std::isfinite(x[i])?std::clamp(x[i]*gain,-.35f,.35f):0.f;
                for(int c=0;c<outChannels;++c)if(output[c])output[c][offset+i]=sample;
            }
            offset+=count;
        }
    }
private:
    Processor& p;
    juce::AudioBuffer<float> scratch{1,256};
    juce::MidiBuffer midi;
    std::atomic<bool> ready{false},armed{false};
    float gain=0,rampStep=.001f;
};

}
