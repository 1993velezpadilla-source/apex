#pragma once
#include "../../../My DAW/DAW_Core/Source/UtilityCore/PluginDspPolicy.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include "../Prototype/VocalPlaybackCache.h"
#include "../../../My DAW/DAW_Core/Source/PluginHostCore/VocalPlaybackScope.h"
#include "ResearchEditor.h"
#include "../../../My DAW/DAW_Core/Source/PluginHostCore/BypassInputHistory.h"
#include <memory>

// APEX Native Evo insert.
// The reported latency is the nominal unity-ratio transport delay;
// variable-delay pitch shifting still requires host/PDC certification.
namespace apex::v3::native {
class Processor final : public juce::AudioPluginInstance, public apex::BypassInputHistory {
public:
    static constexpr int uniqueId=0x41544c33;
    // Evo manual specifies detune +/-100 cents around concert A440.
    static constexpr float a4Min=415.3047f, a4Max=466.16376f;
    static constexpr const char* identifier="APEX::LiveTuneV3";
    Processor():juce::AudioPluginInstance(BusesProperties()
        .withInput("Input",juce::AudioChannelSet::mono(),true)
        .withOutput("Output",juce::AudioChannelSet::mono(),true)),
        state(*this,nullptr,"APEXLiveTuneV3",layout()),
        engine(std::make_unique<VocalCorrectionPrototype>()) {
        tracking=state.getRawParameterValue("tracking");
        speed=state.getRawParameterValue("retune");
        human=state.getRawParameterValue("humanize");
        flex=state.getRawParameterValue("flex");
        a4=state.getRawParameterValue("a4");
        range=state.getRawParameterValue("range");
        key=state.getRawParameterValue("key");
        scale=state.getRawParameterValue("scale");
        noteMask=state.getRawParameterValue("noteMask");
    }
    const juce::String getName() const override {return "APEX Live Tune V3";}
    void fillInPluginDescription(juce::PluginDescription& d) const override { describe(d); }
    static void describe(juce::PluginDescription& d) {
        d.name=d.descriptiveName="APEX Live Tune V3";
        d.fileOrIdentifier=identifier;d.pluginFormatName="APEX Native";
        d.manufacturerName="APEX";d.category="Pitch Shift";d.version="0.3.0-research";
        d.uniqueId=d.deprecatedUid=uniqueId;d.isInstrument=false;
        d.numInputChannels=d.numOutputChannels=1;
    }
    bool isBusesLayoutSupported(const BusesLayout& b) const override{
        return b.getMainInputChannelSet()==juce::AudioChannelSet::mono()
            &&b.getMainOutputChannelSet()==juce::AudioChannelSet::mono();
    }
    void prepareToPlay(double rate,int block) override{
        playback.reset();
        sr=rate;
        setRateAndBufferSizeDetails(rate,block);
        reset();
        // Inspect installed RAM only during preparation, never in render().
        int androidMemoryMiB=0;
#if defined(__ANDROID__) || (defined(JUCE_ANDROID) && JUCE_ANDROID)
        androidMemoryMiB=juce::SystemStats::getMemorySizeInMegabytes();
#endif
        if(ready)playback=VocalPlaybackCache::create(androidMemoryMiB,block);
        setLatencySamples(ready?engine->nominalDelaySamples():0);
    }
    void reset() override{
        if(playback)playback->interrupt();
        visual.rangeCapture.interrupt();
        ready=engine->prepare(sr,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms);
        visual.peak.store(0.f,std::memory_order_relaxed);
        visual.notes.store(0,std::memory_order_relaxed);
        bypassHistory.fill(0);bypassWrite=0;bypassInitialized=false;bypassBlend=0;
    }
    void releaseResources() override{playback.reset();visual.rangeCapture.interrupt();ready=false;visual.peak.store(0.f,std::memory_order_relaxed);visual.notes.store(0,std::memory_order_relaxed);bypassHistory.fill(0);bypassWrite=0;bypassInitialized=false;bypassBlend=0;}
    void processBlock(juce::AudioBuffer<float>& buffer,juce::MidiBuffer&) override{render(buffer,false);}
    void ingestDryInput(const float* left,const float* right,int frames) noexcept override {
        if(playback)playback->interrupt();
        visual.rangeCapture.interrupt();
        if(!ready||!left||frames<=0)return;
        std::array<float,256> mono;
        for(int offset=0;offset<frames;){
            const int n=std::min(256,frames-offset);
            for(int i=0;i<n;++i){
                const int t=offset+i;
                const float x=right?.5f*(left[t]+right[t]):left[t];
                mono[i]=std::isfinite(x)?x:0.f;
                bypassHistory[bypassWrite]=mono[i];
                bypassWrite=(bypassWrite+1)%int(bypassHistory.size());
            }
            engine->ingestBypassed(mono.data(),n);
            offset+=n;
        }
        // The slot owns this crossfade. Do not apply a second fade on resume.
        bypassInitialized=false;
        visual.peak.store(0.f,std::memory_order_relaxed);
        visual.notes.store(0,std::memory_order_relaxed);
    }
    void processBlockBypassed(juce::AudioBuffer<float>& buffer,juce::MidiBuffer&) override{render(buffer,true);}
    double getTailLengthSeconds() const override{return .06;}
    bool acceptsMidi() const override{return false;}
    bool producesMidi() const override{return false;}
    bool isMidiEffect() const override{return false;}
    int getNumPrograms() override{return 1;}
    int getCurrentProgram() override{return 0;}
    void setCurrentProgram(int) override{}
    const juce::String getProgramName(int) override{return {};}
    void changeProgramName(int,const juce::String&) override{}
    // UI telemetry only. Exposed to the isolated native acceptance harness.
    void applyAutoKey(int tonality) {
        jassert(tonality >= 0 && tonality < 24);
        const auto setChoice = [this](const char* id, float units) {
            auto* param = state.getParameter(id);
            const float value = param->convertTo0to1(units);
            if (value == param->getValue()) return;
            param->beginChangeGesture();
            param->setValueNotifyingHost(value);
            param->endChangeGesture();
        };
        setChoice("key", float(tonality % 12));
        setChoice("scale", tonality < 12 ? 1.f : 2.f);
        setChoice("noteMask", 0.f);
    }
    VoiceVisualSignal& visualSignal() noexcept{return visual;}
    bool hasEditor() const override{return true;}
    juce::AudioProcessorEditor* createEditor() override{return new ResearchEditor(*this,state,visual);}
    void getStateInformation(juce::MemoryBlock& dest) override{
        if(auto xml=state.copyState().createXml())copyXmlToBinary(*xml,dest);
    }
    void setStateInformation(const void* data,int bytes) override{
        if(auto xml=getXmlFromBinary(data,bytes))
            if(xml->hasTagName(state.state.getType()))state.replaceState(juce::ValueTree::fromXml(*xml));
    }
private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout(){
        juce::AudioProcessorValueTreeState::ParameterLayout p;
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("retune",1),"Retune Speed",0.f,400.f,20.f));
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("humanize",1),"Humanize",0.f,1.f,0.f));
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("flex",1),"Flex Tune",0.f,1.f,0.f));
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("a4",1),"A4 Reference",juce::NormalisableRange<float>{a4Min,a4Max,0.f},440.f));
        p.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID("range",1),"Vocal Range",juce::StringArray{"Full","Baritone / Bass","Alto / Tenor","Soprano"},0));
        p.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID("key",1),"Key",juce::StringArray{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"},0));
        p.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID("noteMask",1),"Custom Notes",0,4095,0));
        p.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID("scale",1),"Scale",juce::StringArray{"Chromatic","Major","Minor"},0));
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("tracking",1),"Tracking",
            juce::NormalisableRange<float>{0.f,100.f,1.f},50.f));
        return p;
    }
    VoiceVisualSignal visual;
    juce::AudioProcessorValueTreeState state;
    std::unique_ptr<VocalCorrectionPrototype> engine;
    std::unique_ptr<VocalPlaybackCache> playback;
    std::atomic<float>* tracking=nullptr,*speed=nullptr,*human=nullptr,*flex=nullptr,*a4=nullptr,*range=nullptr,*key=nullptr,*scale=nullptr,*noteMask=nullptr;
    std::array<float,4096> bypassHistory{};
    int bypassWrite=0;
    bool bypassInitialized=false;
    int bypassBlend=0;
    double sr=0;
    bool ready=false;
    static float read(const std::atomic<float>* p,float fallback,float lo,float hi) noexcept{
        const float v=p->load(std::memory_order_relaxed);
        return std::isfinite(v)?std::clamp(v,lo,hi):fallback;
    }
    void render(juce::AudioBuffer<float>& buffer,bool bypass) noexcept{
        if(!ready||buffer.getNumChannels()!=1){buffer.clear();return;}
        Controls c{};
        c.retuneMs=read(speed,20,0,400);c.humanize=read(human,0,0,1);c.flexTune=read(flex,0,0,1);c.a4=read(a4,440,a4Min,a4Max);
        c.tracking=read(tracking,50,0,100);
        c.vocalRange=static_cast<VocalRange>(int(std::lround(read(range,0,0,3))));
        c.root=unsigned(std::lround(read(key,0,0,11)));
        const int mode=int(std::lround(read(scale,0,0,2)));
        c.mask=mode==1?0xAB5:mode==2?0x5AD:0xFFF;
        const unsigned custom=unsigned(std::lround(read(noteMask,0,0,4095)));
        if(custom!=0)c.mask=((custom>>c.root)|(custom<<(12-c.root)))&0xFFF;
        if(!engine->setControls(c)){buffer.clear();return;}
        float* x=buffer.getWritePointer(0);
        const auto timeline=apex::VocalPlaybackScope::position;
        const bool usePlayback=playback && !bypass && timeline>=0 &&
            timeline<=std::numeric_limits<std::int64_t>::max()-buffer.getNumSamples();
        const bool restOnly=playback && !bypass && !usePlayback;
        if(playback && !usePlayback && !restOnly)playback->interrupt();
        const bool repeating=usePlayback && playback->repeating(timeline,buffer.getNumSamples(),
                                                               apex::VocalPlaybackScope::loopFrames);
        if(bypass)visual.rangeCapture.interrupt();
        else visual.rangeCapture.push(x,buffer.getNumSamples(),sr);
        const int delay=engine->nominalDelaySamples();
        // Fixed-size chunks; no allocation or per-sample engine dispatch.
        // Initial bypass state is immediate after reset. Subsequent changes
        // crossfade over 5 ms; only the transition mixes wet and delayed dry.
        const int fadeSamples=std::max(1,int(std::round(sr*.005)));
        const int target=bypass?fadeSamples:0;
        if(!bypassInitialized){bypassBlend=target;bypassInitialized=true;}
        const bool meter=visual.enabled.load(std::memory_order_relaxed)&&!bypass;
        float inputPeak=0.f;
        // Each used dry sample is written before it is read. Avoid clearing
        // a whole 256-frame scratch buffer for each small audio callback.
        std::array<float,256> delayed;
        int offset=0;
#if APEX_DSP_OPTIMIZED
        // Range capture already saw the input. The cache proves that both
        // the new block and the entire retained bypass ring are silent.
        // Advance the dry write head, then publish normal meter telemetry.
        static_assert(std::tuple_size<decltype(bypassHistory)>::value<=VocalPlaybackCache::dryHistoryLimit);
        if(playback && !bypass && bypassBlend==0 &&
           playback->trySilentBlock(*engine,x,buffer.getNumSamples(),usePlayback)){
            offset=buffer.getNumSamples();
            bypassWrite=(bypassWrite+offset)%int(bypassHistory.size());
        }
#endif
        for(;offset<buffer.getNumSamples();){
            int count=std::min(256,buffer.getNumSamples()-offset);
            if (bypass && bypassBlend < target) count=std::min(count,target-bypassBlend);
            // Between bypass fades the delayed tap is never audible. Keep
            // the complete dry history for a change on the very next frame.
            const bool steadyWet=!bypass && bypassBlend==0;
#if APEX_DSP_OPTIMIZED
            // Both settled states need the entire input in dry history.
            // Keep the per-sample delay tap for transitions only.
            if(steadyWet || (bypass && bypassBlend==fadeSamples)){
#else
            if(steadyWet){
#endif
                auto* input=x+offset;
                for(int i=0;i<count;++i){
                    if(!std::isfinite(input[i]))input[i]=0;
                    if(meter)inputPeak=std::max(inputPeak,std::abs(input[i]));
                }
                const int size=int(bypassHistory.size());
                const int first=std::min(count,size-bypassWrite);
                std::copy_n(input,first,bypassHistory.data()+bypassWrite);
                if(first<count)std::copy_n(input+first,count-first,bypassHistory.data());
                bypassWrite=(bypassWrite+count)%size;
            }else{
                for(int i=0;i<count;++i){
                    float& sample=x[offset+i];
                    if(!std::isfinite(sample))sample=0;
                    if(meter)inputPeak=std::max(inputPeak,std::abs(sample));
                    delayed[i]=bypassHistory[(bypassWrite+int(bypassHistory.size())-delay)%int(bypassHistory.size())];
                    bypassHistory[bypassWrite]=sample;
                    bypassWrite=(bypassWrite+1)%int(bypassHistory.size());
                }
            }
            if (bypass && bypassBlend == fadeSamples) {
                engine->ingestBypassed(x + offset, count);
#if APEX_DSP_OPTIMIZED
                // The 256-frame chunk plus the longest nominal tap (72
                // samples) fits in the dry ring. Read the delayed span
                // only after both the engine and ring consumed the input.
                constexpr int size=int(std::tuple_size<decltype(bypassHistory)>::value);
                static_assert(size>=256+72);
                const int readAt=(bypassWrite+size-count-delay)%size;
                const int first=std::min(count,size-readAt);
                std::copy_n(bypassHistory.data()+readAt,first,x+offset);
                if(first<count)std::copy_n(bypassHistory.data(),count-first,x+offset+first);
#else
                std::copy_n(delayed.data(), count, x + offset);
#endif
                offset += count;
                continue;
            }
            if(usePlayback)playback->render(*engine,x+offset,count,timeline+offset,repeating,true);
            else if(restOnly)playback->renderWithoutReplay(*engine,x+offset,count);
            else engine->process(x+offset,x+offset,count);
            if(!steadyWet){
                for(int i=0;i<count;++i){
                    if(bypassBlend<target)++bypassBlend;
                    else if(bypassBlend>target)--bypassBlend;
                    if(bypassBlend==fadeSamples)x[offset+i]=delayed[i];
                    else if(bypassBlend>0) {
                        const float dry=float(bypassBlend)/float(fadeSamples);
                        x[offset+i]+=(delayed[i]-x[offset+i])*dry;
                    }
                }
            }
            offset+=count;
        }
        if(meter){
            // Preserve short peaks across multiple callbacks before the UI
            // consumes the meter. Single audio producer, one UI consumer.
            const float peak=std::min(1.f,inputPeak);
            float previous=visual.peak.load(std::memory_order_relaxed);
            for(int attempt=0;attempt<2&&previous<peak;++attempt)
                if(visual.peak.compare_exchange_strong(previous,peak,std::memory_order_relaxed))break;
            int pair=0;
            const double hz=engine->detectedHz();
            const int target=engine->targetNote();
            if(inputPeak>1.e-4f&&std::isfinite(hz)&&hz>0.&&target>=0){
                const double midi=69.+12.*std::log2(hz/c.a4);
                if(std::isfinite(midi)&&midi>=-.5&&midi<127.5){
                    pair=VoiceVisualSignal::pack(int(std::lround(midi)),target);
                    visual.cents.store(float((midi-std::round(midi))*100.),std::memory_order_relaxed);
                }
            }
            visual.notes.store(pair,std::memory_order_relaxed);
        }else{
            visual.peak.store(0.f,std::memory_order_relaxed);
            visual.notes.store(0,std::memory_order_relaxed);
        }
    }
};
}
