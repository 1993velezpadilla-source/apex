#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <JuceHeader.h>
#include "ApexEssentialEngines.h"

namespace APEX::EssentialFX {
enum class Kind { Wide, Flanger, DeClick, Chorus };
struct Control { const char* id; const char* name; float lo, hi, initial, skew; const char* unit; };
inline constexpr int programCount = 10;
struct Profile {
    const char* name; const char* title; const char* subtitle; const char* identifier;
    const char* category; int uid; int controls; std::array<Control, 6> control;
    const char* option; const char* optionId;
    std::array<const char*, programCount> presetNames;
    std::array<std::array<float, 6>, programCount> presets;
};
inline const Profile& profile(Kind kind) {
    static const Profile wide {
        "APEX Halo Wide", "Halo", "STEREO WIDENER", "APEX::HaloWide", "Spatial", 0x41584857, 3,
        {{{"width","WIDTH",0,200,100,1,"%"}, {"low","LOW BYPASS",20,2000,120,.4f,"Hz"},
          {"output","OUTPUT",-24,12,0,1,"dB"}, {}, {}, {}}}, "MONO CHECK", "mono",
        {{"Natural Space","Vocal Halo","Wide Atmosphere","Bass Protected",
          "Subtle Master","Hook Doubles","Tight Center","Acoustic Pair","Air Band","Wide Pads"}},
        {{{100,120,0,0,0,0},{65,220,0,0,0,0},{170,180,-2,0,0,0},{90,450,0,0,0,0},
          {108,170,-0.5f},{148,240,-1},{45,130,0},{118,155,-0.5f},{155,1400,-1},{185,320,-3}}}
    };
    static const Profile flanger {
        "APEX Flux Flanger", "Flux", "STEREO FLANGER", "APEX::FluxFlanger", "Modulation", 0x41584646, 6,
        {{{"rate","RATE",.02f,10,.25f,.35f,"Hz"}, {"depth","DEPTH",0,100,60,1,"%"},
          {"delay","DELAY",.2f,10,2,.6f,"ms"}, {"feedback","FEEDBACK",-90,90,35,1,"%"},
          {"mix","MIX",0,100,40,1,"%"}, {"output","OUTPUT",-24,12,0,1,"dB"}}}, nullptr, nullptr,
        {{"Gentle Sweep","Jet Stream","Hollow Motion","Slow Drift",
          "Soft Doubles","Tape Arc","Metallic Edge","Liquid Keys","Rotor","Deep Comb"}},
        {{{.25f,60,2,35,40,0},{.18f,90,3,75,50,-3},{.7f,50,1,-65,50,-2},{.05f,85,5,40,35,0},
          {0.32f,28,3,10,18,0},{0.09f,75,1.5f,48,32,-1},{1.1f,35,0.6f,70,38,-2},{0.4f,65,6,22,25,0},{3.5f,25,4,15,29,-1},{0.13f,70,8,-72,45,-3}}}
    };
    static const Profile click {
        "APEX De-click", "De-click", "SHORT IMPULSE REPAIR", "APEX::DeClick", "Restoration", 0x41584443, 4,
        {{{"sensitivity","SENSITIVITY",0,100,50,1,"%"}, {"width","MAX CLICK",.02f,1,.5f,.6f,"ms"},
          {"amount","REPAIR",0,100,100,1,"%"}, {"output","OUTPUT",-24,12,0,1,"dB"}, {}, {}}},
        "CLICKS ONLY", "difference",
        {{"Vocal Cleanup","Gentle Repair","Digital Clicks","Short Pops",
          "Mouth Ticks","Light Vinyl","Micro Spikes","Dialogue","Transient Safe","Dense Crackle"}},
        {{{50,.5f,100,0,0,0},{25,.25f,75,0,0,0},{65,.08f,100,0,0,0},{65,1,100,0,0,0},
          {43,0.35f,85,0},{54,0.6f,65,0},{78,0.05f,96,0},{39,0.45f,80,0},{18,0.12f,45,0},{74,0.72f,92,0}}}
    };
    static const Profile chorus {
        "APEX Bloom Chorus", "Bloom", "THREE VOICE CHORUS", "APEX::BloomChorus", "Modulation", 0x41584243, 6,
        {{{"rate","RATE",.02f,6,.6f,.35f,"Hz"}, {"depth","DEPTH",0,100,40,1,"%"},
          {"delay","DELAY",8,30,16,1,"ms"}, {"width","STEREO",0,100,75,1,"%"},
          {"mix","MIX",0,100,35,1,"%"}, {"output","OUTPUT",-24,12,0,1,"dB"}}}, nullptr, nullptr,
        {{"Soft Bloom","Vocal Ensemble","Lush Keys","Slow Shimmer",
          "Lead Double","Wide Hook","Glass Guitar","Tape Flutter","Dream Pads","Fast Ensemble"}},
        {{{.6f,40,16,75,35,0},{.8f,30,18,85,25,0},{.35f,65,22,100,50,-1},{.12f,80,25,90,40,-1},
          {0.38f,18,13,65,16,0},{0.45f,46,24,100,32,-1},{0.85f,25,12,75,24,0},{2.6f,12,9,35,20,0},{0.16f,75,28,100,55,-2},{1.6f,40,18,90,33,-1}}}
    };
    switch(kind) { case Kind::Wide: return wide; case Kind::Flanger: return flanger;
        case Kind::DeClick: return click; case Kind::Chorus: return chorus; }
    return wide;
}
inline juce::PluginDescription descriptionFor(Kind k) {
    const auto& p = profile(k); juce::PluginDescription d;
    d.name = d.descriptiveName = p.name; d.pluginFormatName = "APEX Native";
    d.manufacturerName = "APEX"; d.category = p.category; d.version = "1.0.0";
    d.fileOrIdentifier = p.identifier; d.uniqueId = d.deprecatedUid = p.uid;
    d.numInputChannels = d.numOutputChannels = 2; d.isInstrument = false;
    return d;
}
inline bool isDescription(const juce::PluginDescription& d, Kind k) {
    const auto& p = profile(k);
    return d.pluginFormatName.equalsIgnoreCase("APEX Native") && d.uniqueId == p.uid && d.fileOrIdentifier == p.identifier;
}
template<Kind K> class Editor;
template<Kind K> class Processor final : public juce::AudioPluginInstance {
    using AP = juce::AudioProcessorValueTreeState;
    static AP::ParameterLayout layout() {
        AP::ParameterLayout result; const auto& p = profile(K);
        for(int i=0; i<p.controls; ++i) {
            const auto& c = p.control[size_t(i)];
            result.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{c.id,1},c.name,
                juce::NormalisableRange<float>(c.lo,c.hi,0,c.skew),c.initial));
        }
        if(p.optionId) result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{p.optionId,1},p.option,false));
        result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"bypass",1},"Bypass",false));
        return result;
    }
public:
    Processor() : AudioPluginInstance(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true)
         .withOutput("Output",juce::AudioChannelSet::stereo(),true)), state(*this,nullptr,juce::String(profile(K).identifier).removeCharacters(":")+"State",layout()) {
        for(int i=0;i<profile(K).controls;++i) raw[size_t(i)] = state.getRawParameterValue(profile(K).control[size_t(i)].id);
        bypassRaw = state.getRawParameterValue("bypass");
        if(profile(K).optionId) optionRaw = state.getRawParameterValue(profile(K).optionId);
    }
    const juce::String getName() const override { return profile(K).name; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d = descriptionFor(K); }
    AP& parameters() noexcept { return state; }
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        const auto in=l.getMainInputChannelSet(),out=l.getMainOutputChannelSet();
        return (in==juce::AudioChannelSet::mono() || in==juce::AudioChannelSet::stereo())
            && (out==in || (in==juce::AudioChannelSet::mono() && out==juce::AudioChannelSet::stereo()));
    }
    void prepareToPlay(double sr,int) override {
       #if APEX_DSP_OPTIMIZED
        previousDb=0.f; gain=1.f;
       #endif
        const double rate = std::isfinite(sr) && sr>0 ? sr : 48000;
        if constexpr(K==Kind::Wide) wide.prepare(rate);
        else if constexpr(K==Kind::DeClick) { click.prepare(rate); setLatencySamples(click.latency()); }
        else modulation.prepare(rate);
        for(int i=0;i<profile(K).controls;++i) ramps[size_t(i)].prepare(rate,read(i));
        enabled.prepare(rate,bypassRaw->load()>=.5f?0.f:1.f,.005);
        option.prepare(rate,optionRaw?optionRaw->load():0.f,.005);
        prepared = true; clearMeter();
    }
    void releaseResources() override { prepared=false; }
    void reset() override { wide.reset(); modulation.reset(); click.reset(); clearMeter(); }
    void processBlock(juce::AudioBuffer<float>& buffer,juce::MidiBuffer&) override { process(buffer,false); }
    void processBlockBypassed(juce::AudioBuffer<float>& buffer,juce::MidiBuffer&) override { process(buffer,true); }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return K==Kind::Flanger?3:K==Kind::Chorus?.08:K==Kind::Wide?.3:.002; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return state.getParameter("bypass"); }
    int getNumPrograms() override { return programCount; }
    int getCurrentProgram() override { return program.load(std::memory_order_relaxed); }
    void setCurrentProgram(int p) override {
        if(p<0 || p>=programCount) return;
        const auto& spec=profile(K);
        for(int i=0;i<spec.controls;++i) { auto* param=state.getParameter(spec.control[size_t(i)].id);
            param->setValueNotifyingHost(param->convertTo0to1(spec.presets[size_t(p)][size_t(i)])); }
        if(spec.optionId) state.getParameter(spec.optionId)->setValueNotifyingHost(0);
        program.store(p,std::memory_order_relaxed);
    }
    const juce::String getProgramName(int p) override { return p>=0&&p<programCount?profile(K).presetNames[size_t(p)]:""; }
    void changeProgramName(int,const juce::String&) override {}
    bool modified() const noexcept {
        const auto& spec=profile(K);const int p=program.load(std::memory_order_relaxed);
        for (int i=0;i<spec.controls;++i) {
            const float expected=spec.presets[size_t(p)][size_t(i)];
            // Skewed frequency controls lose a few ULPs on the JUCE round trip.
            if (std::abs(read(i)-expected)>std::max(.0001f, std::abs(expected)*.000001f)) return true;
        }
        return optionRaw && optionRaw->load()>=.5f;
    }
    void getStateInformation(juce::MemoryBlock& data) override {
        auto tree=state.copyState();tree.setProperty("program",program.load(std::memory_order_relaxed),nullptr);
        if(auto xml=tree.createXml())copyXmlToBinary(*xml,data);
    }
    void setStateInformation(const void* data,int size) override {
        if(auto xml=getXmlFromBinary(data,size))if(xml->hasTagName(state.state.getType())) {
            auto tree=juce::ValueTree::fromXml(*xml);
            program.store(juce::jlimit(0,programCount-1,int(tree.getProperty("program",0))),std::memory_order_relaxed);
            state.replaceState(tree);
        }
    }
    struct Meter { float input, output, correlation, side; uint64_t repairs; uint32_t sequence; };
    Meter meter() const noexcept { return {inputPeak.load(),outputPeak.load(),correlation.load(),sideLevel.load(),repairCount.load(),sequence.load()}; }
private:
   #if APEX_DSP_OPTIMIZED
    // Audio thread only. Reuse the identical converted gain across calls.
    float previousDb=0.f, gain=1.f;
   #endif
    float read(int i) const noexcept {
        const auto& c=profile(K).control[size_t(i)];const float v=raw[size_t(i)]->load(std::memory_order_relaxed);
        return std::isfinite(v)?std::clamp(v,c.lo,c.hi):c.initial;
    }
    void clearMeter() noexcept { inputPeak.store(0);outputPeak.store(0);correlation.store(1);sideLevel.store(0);repairCount.store(0);sequence.store(0); }
    void process(juce::AudioBuffer<float>& b,bool hostBypass) noexcept {
        juce::ScopedNoDenormals guard;
        if(!prepared || b.getNumChannels()<1 || b.getNumSamples()==0)return;
       #if APEX_DSP_OPTIMIZED
        constexpr int count=K==Kind::Wide?3:K==Kind::DeClick?4:6;
        jassert(count==profile(K).controls);
       #else
        const int count=profile(K).controls;
       #endif
        for(int i=0;i<count;++i)ramps[size_t(i)].set(read(i));
        enabled.set(hostBypass || bypassRaw->load(std::memory_order_relaxed)>=.5f?0.f:1.f);
        option.set(optionRaw&&optionRaw->load(std::memory_order_relaxed)>=.5f?1.f:0.f);
        auto* l=b.getWritePointer(0);auto* r=b.getNumChannels()>1?b.getWritePointer(1):nullptr;
        const bool monoInput=getTotalNumInputChannels()==1;
        float inPeak=0,outPeak=0;double ll=0,rr=0,lr=0,ss=0;
       #if !APEX_DSP_OPTIMIZED
        float previousDb=0.f, gain=1.f;
       #endif
       #if APEX_DSP_OPTIMIZED
        // Keep exact sample ramps while a control moves. Once settled,
        // use the same values throughout this block.
        std::array<float,6> v{};
        [[maybe_unused]] Modulation::TapFrame taps[Modulation::tileSize];
        bool moving=false;
        for(int i=0;i<count;++i){
            const auto& ramp=ramps[size_t(i)];
            v[size_t(i)]=ramp.value;
            moving=moving||ramp.remaining!=0;
        }
       #endif
        for(int n=0;n<b.getNumSamples();++n) {
            const float dryL=finite(l[n]),dryR=monoInput||!r?dryL:finite(r[n]);
            float left=dryL,right=dryR,refL=dryL,refR=dryR;
           #if APEX_DSP_OPTIMIZED
            if(moving)for(int i=0;i<count;++i)v[size_t(i)]=ramps[size_t(i)].next();
           #else
            std::array<float,6> v{};for(int i=0;i<count;++i)v[size_t(i)]=ramps[size_t(i)].next();
           #endif
            const float active=enabled.next(),opt=option.next();
            if constexpr(K==Kind::Wide) {
                wide.tick(left,right,v[0],v[1],false);
                const float mid=(left+right)*.5f;left+=opt*(mid-left);right+=opt*(mid-right);
            } else if constexpr(K==Kind::DeClick) {
                click.tick(left,right,v[0],v[1],v[2],refL,refR,active>.0001f);
                left+=opt*((refL-left)-left);right+=opt*((refR-right)-right);
           #if APEX_DSP_OPTIMIZED
            } else {
                const Modulation::TapFrame* frame=nullptr;
                if constexpr (Modulation::canTile) {
                    if (!moving) {
                        constexpr int size=Modulation::tileSize;
                        if (n%size==0)
                            modulation.prepareTaps<K==Kind::Chorus>(taps,std::min(size,b.getNumSamples()-n),
                                                                    v[0],v[1],v[2],v[3]);
                        frame=&taps[n%size];
                    }
                }
                if constexpr (K==Kind::Flanger) {
                    // Keep the controls in the sample loop for the compact two-tap
                    // kernel. Inlining the larger six-tap chorus causes spills.
                   #if defined(__clang__) && __clang_major__ >= 15 && defined(__OPTIMIZE__)
                    [[clang::always_inline]]
                   #endif
                    modulation.render<false>(left,right,v[0],v[1],v[2],v[3],v[4],frame);
                } else {
                    modulation.render<true>(left,right,v[0],v[1],v[2],v[3],v[4],frame);
                }
            }
           #else
            } else modulation.tick(left,right,K==Kind::Chorus,v[0],v[1],v[2],v[3],v[4]);
           #endif
            // Preserve the exact dry path at nominal 0 dB across compilers.
            const float db=v[size_t(count-1)];
            if(db!=previousDb) {
                gain=std::abs(db)<1.e-6f ? 1.f : std::pow(10.f,db*.05f);
                previousDb=db;
            }
            left=refL+active*(left*gain-refL);right=refR+active*(right*gain-refR);
            l[n]=r?left:(left+right)*.5f;if(r)r[n]=right;
            inPeak=std::max(inPeak,std::max(std::abs(dryL),std::abs(dryR)));
            outPeak=std::max(outPeak,std::max(std::abs(left),std::abs(right)));
            ll+=double(left)*left;rr+=double(right)*right;lr+=double(left)*right;
            ss+=double(left-right)*(left-right)*.25;
        }
        for(int c=2;c<b.getNumChannels();++c)b.clear(c,0,b.getNumSamples());
        inputPeak.store(inPeak,std::memory_order_relaxed);outputPeak.store(outPeak,std::memory_order_relaxed);
        correlation.store(float(ll*rr>1e-20?std::clamp(lr/std::sqrt(ll*rr),-1.0,1.0):1),std::memory_order_relaxed);
        sideLevel.store(float(std::sqrt(ss/b.getNumSamples())),std::memory_order_relaxed);
        if constexpr(K==Kind::DeClick)repairCount.store(click.count(),std::memory_order_relaxed);
        sequence.fetch_add(1,std::memory_order_relaxed);
    }
    AP state; std::array<std::atomic<float>*,6> raw{};
    std::atomic<float>* bypassRaw=nullptr;std::atomic<float>* optionRaw=nullptr;
    std::array<Ramp,6> ramps;Ramp enabled,option;bool prepared=false;
    Widener wide;Modulation modulation;DeClick click;
    std::atomic<int> program{0};std::atomic<float> inputPeak{0},outputPeak{0},correlation{1},sideLevel{0};
    std::atomic<uint64_t> repairCount{0};std::atomic<uint32_t> sequence{0};
};
} // namespace APEX::EssentialFX
#include "ApexEssentialEditors.h"

namespace APEX::EssentialFX {
inline std::unique_ptr<juce::AudioPluginInstance> create(const juce::PluginDescription& d) {
    if(isDescription(d,Kind::Wide))return std::make_unique<Processor<Kind::Wide>>();
    if(isDescription(d,Kind::Flanger))return std::make_unique<Processor<Kind::Flanger>>();
    if(isDescription(d,Kind::DeClick))return std::make_unique<Processor<Kind::DeClick>>();
    if(isDescription(d,Kind::Chorus))return std::make_unique<Processor<Kind::Chorus>>();
    return {};
}
} // namespace APEX::EssentialFX
