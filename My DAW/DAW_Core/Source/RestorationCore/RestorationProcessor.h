#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <JuceHeader.h>
#include <cstdint>
#include <memory>
#include "RestorationDsp.h"

namespace APEX::Restoration {
struct Design {
    Mode mode;
    const char *name,*id,*action,*subtitle;
    int uid;
    juce::uint32 accent, paper;
};
inline constexpr Design designs[]{
    {Mode::Peak,"Crest Repair","APEX::CrestRepair","Reconstruction","De-clipper",0x41584352,0xffaa482b,0xfff5e5d3},
    {Mode::Noise,"Still Voice","APEX::StillVoice","Noise reduction","Vocal noise reduction",0x41585356,0xff176456,0xffdfede1},
    {Mode::Room,"Room Lift","APEX::RoomLift","Room reduction","Vocal de-reverb",0x4158524c,0xff235f85,0xffe0eaf1}
};
inline juce::PluginDescription description(const Design& design) {
    juce::PluginDescription d; d.name=juce::String("APEX ")+design.name;
    d.descriptiveName=d.name+" - "+design.subtitle;
    d.manufacturerName="APEX"; d.category="Restoration"; d.pluginFormatName="APEX Native";
    d.fileOrIdentifier=design.id; d.uniqueId=d.deprecatedUid=design.uid; d.version="1.0";
    d.numInputChannels=d.numOutputChannels=2; return d;
}
inline const Design* find(const juce::String& id) {
    for(const auto& d:designs) if(id==d.id) return &d;
    return nullptr;
}
inline const Design* match(const juce::PluginDescription& d) {
    auto* design=find(d.fileOrIdentifier);
    return design && design->uid==d.uniqueId && d.pluginFormatName=="APEX Native"?design:nullptr;
}

class Processor final : public juce::AudioPluginInstance {
    using AP=juce::AudioProcessorValueTreeState;
    static AP::ParameterLayout layout(const Design& d) {
        AP::ParameterLayout p;
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"amount",1},d.action,0.f,100.f,d.mode==Mode::Peak?100.f:70.f));
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"trim",1},"Output", -18.f,6.f,0.f));
        p.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"difference",1},"Listen to difference",false));
        p.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"bypass",1},"Bypass",false));
        return p;
    }
public:
    explicit Processor(const Design& d):AudioPluginInstance(BusesProperties()
        .withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)),
        design(d),state(*this,nullptr,juce::String(d.id).removeCharacters(":"),layout(d)) {
        // Keep FFT workspaces off the crest-only processor. Construction
        // is on the host control thread, never on a playback callback.
        if (d.mode!=Mode::Peak) spectral=std::make_unique<SpectralRepair>(d.mode);
    }
    const Design design;
    AP state;
    std::atomic<float> change{0},peak{0};
    const juce::String getName() const override { return description(design).name; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d=description(design); }
    bool isBusesLayoutSupported(const BusesLayout& b) const override {
        const auto in=b.getMainInputChannelSet(),out=b.getMainOutputChannelSet();
        return (in==juce::AudioChannelSet::mono() || in==juce::AudioChannelSet::stereo()) &&
               (out==in || (in==juce::AudioChannelSet::mono() && out==juce::AudioChannelSet::stereo()));
    }
    void prepareToPlay(double rate,int) override {
        if(design.mode==Mode::Peak) for(auto& c:crest) c.prepare(rate);
        else spectral->prepare(rate);
        setLatencySamples(design.mode==Mode::Peak?crest[0].latency():SpectralRepair::size);
        for(auto* ramp:{&amount,&trim,&difference,&enabled}) ramp->reset(rate,.012);
        amount.setCurrentAndTargetValue(amountRaw->load()*.01f);
        trim.setCurrentAndTargetValue(trimGain());
        difference.setCurrentAndTargetValue(diffRaw->load()); enabled.setCurrentAndTargetValue(1-bypassRaw->load());
        prepared=true; reset();
    }
    void reset() override {
        if (spectral) spectral->reset();
        else for(auto& c:crest) c.reset();
        change=0; peak=0;
    }
    void releaseResources() override { prepared=false; }
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override { process(b,false); }
    void processBlockBypassed(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override { process(b,true); }
    bool acceptsMidi() const override {return false;}
    bool producesMidi() const override {return false;}
    double getTailLengthSeconds() const override {return 0;}
    int getNumPrograms() override {return 1;}
    int getCurrentProgram() override {return 0;}
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override {return "Default";}
    void changeProgramName(int,const juce::String&) override {}
    bool hasEditor() const override {return true;}
    juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorParameter* getBypassParameter() const override {return state.getParameter("bypass");}
    void getStateInformation(juce::MemoryBlock& dest) override {
        if(auto xml=state.copyState().createXml()) copyXmlToBinary(*xml,dest);
    }
    void setStateInformation(const void* data,int n) override {
        if(auto xml=getXmlFromBinary(data,n);xml && xml->hasTagName(state.state.getType()))
            state.replaceState(juce::ValueTree::fromXml(*xml));
    }
private:
    float lastTrimDb=0.f, lastTrimGain=1.f;
    float trimGain() noexcept {
        // A normalized JUCE slider round trip can return -4e-7 dB at
        // nominal zero. Keep the original signal exact at unity.
        const float db=trimRaw->load();
        if(db!=lastTrimDb) {
            lastTrimGain=std::abs(db)<1.e-6f ? 1.f : juce::Decibels::decibelsToGain(db);
            lastTrimDb=db;
        }
        return lastTrimGain;
    }
    // Single audio writer. The meter reader only exchanges the maximum for zero.
    static void publishPeak(std::atomic<float>& meter,float value) {
        if(value>meter.load(std::memory_order_relaxed)) meter.store(value,std::memory_order_relaxed);
    }
   #if APEX_DSP_OPTIMIZED
    static bool overlap(const float* a, const float* b, int n) noexcept {
        const auto x=reinterpret_cast<std::uintptr_t>(a), y=reinterpret_cast<std::uintptr_t>(b);
        return (x<y?y-x:x-y)<std::size_t(n)*sizeof(float);
    }
   #endif
    void process(juce::AudioBuffer<float>& b,bool hostBypass) {
        if(!prepared || !b.getNumSamples() || !b.getNumChannels()) return;
        juce::ScopedNoDenormals guard;
        const int channels=std::min(2,std::min(getTotalNumInputChannels(),b.getNumChannels()));
        if(channels<1) return;
        float maxDelta=0,maxOut=0;
        amount.setTargetValue(amountRaw->load()*.01f);
        trim.setTargetValue(trimGain());
        difference.setTargetValue(diffRaw->load());
        enabled.setTargetValue(1-bypassRaw->load());
        auto samples=b.getArrayOfWritePointers();
       #if APEX_DSP_OPTIMIZED
        if (!amount.isSmoothing() && !trim.isSmoothing()
            && !difference.isSmoothing() && !enabled.isSmoothing()
            && (channels==1 || !overlap(samples[0],samples[1],b.getNumSamples()))) {
            // Independent crest histories. Keep the exact wet/dry operation
            // order even at unity, and continue repair during host bypass.
            const float mix=amount.getCurrentValue(), gain=trim.getCurrentValue();
            const float listen=difference.getCurrentValue(), on=enabled.getCurrentValue();
            if (design.mode!=Mode::Peak) {
                spectral->processSteady(samples,b.getNumSamples(),channels,.5f,[&](float dry,float wet) {
                    const float delta=mix*(wet-dry), normal=dry+delta;
                    const float out=hostBypass?dry:dry+on*(gain*(normal+listen*(-delta-normal))-dry);
                    maxDelta=std::max(maxDelta,std::abs(delta)*(hostBypass?0.f:on));
                    maxOut=std::max(maxOut,std::abs(out));
                    return out;
                });
            } else for(int c=0;c<channels;++c) {
                float* data=samples[c];
                for(int i=0;i<b.getNumSamples();++i) {
                    float dry,wet;
                    crest[c].tick(data[i],dry,wet);
                    const float delta=mix*(wet-dry), normal=dry+delta;
                    const float out=hostBypass?dry:dry+on*(gain*(normal+listen*(delta-normal))-dry);
                    data[i]=out;
                    maxDelta=std::max(maxDelta,std::abs(delta)*(hostBypass?0.f:on));
                    maxOut=std::max(maxOut,std::abs(out));
                }
            }
        } else
       #endif
        for(int i=0;i<b.getNumSamples();++i) {
            float dry[2]{},wet[2]{},in[2]{samples[0][i],channels==2?samples[1][i]:0.f};
            if(design.mode==Mode::Peak) for(int c=0;c<channels;++c) crest[c].tick(in[c],dry[c],wet[c]);
            else spectral->tick(in,dry,wet,channels,.5f);
            const float mix=amount.getNextValue(),gain=trim.getNextValue(),listen=difference.getNextValue(),on=enabled.getNextValue();
            for(int c=0;c<channels;++c) {
                const float delta=mix*(wet[c]-dry[c]);
                const float normal=dry[c]+delta;
                const float monitor=design.mode==Mode::Peak?delta:-delta;
                const float out=hostBypass?dry[c]:dry[c]+on*(gain*(normal+listen*(monitor-normal))-dry[c]);
                samples[c][i]=out;
                maxDelta=std::max(maxDelta,std::abs(delta)*(hostBypass?0.f:on));
                maxOut=std::max(maxOut,std::abs(out));
            }
        }
        if(channels==1 && b.getNumChannels()>1) b.copyFrom(1,0,b,0,0,b.getNumSamples());
        publishPeak(change,maxDelta); publishPeak(peak,maxOut);
    }
    std::atomic<float>*amountRaw=state.getRawParameterValue("amount"),*trimRaw=state.getRawParameterValue("trim"),
        *diffRaw=state.getRawParameterValue("difference"),*bypassRaw=state.getRawParameterValue("bypass");
    juce::SmoothedValue<float> amount,trim,difference,enabled;
    bool prepared=false;
    std::array<PeakRepair,2> crest;
    std::unique_ptr<SpectralRepair> spectral;
};
}
#include "RestorationEditor.h"
