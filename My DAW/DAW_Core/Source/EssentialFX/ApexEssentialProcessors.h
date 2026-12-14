#pragma once
#include <JuceHeader.h>
#include "ApexEssentialEngines.h"

namespace APEX::EssentialFX {
enum class Kind { Wide, Flanger, DeClick, Chorus };
struct Control { const char* id; const char* name; float lo, hi, initial, skew; const char* unit; };
struct Profile {
    const char* name; const char* title; const char* subtitle; const char* identifier;
    const char* category; int uid; int controls; std::array<Control, 6> control;
    const char* option; const char* optionId;
    std::array<const char*, 4> presetNames;
    std::array<std::array<float, 6>, 4> presets;
};
inline const Profile& profile(Kind kind) {
    static const Profile wide {
        "APEX Halo Wide", "Halo", "STEREO WIDENER", "APEX::HaloWide", "Spatial", 0x41584857, 3,
        {{{"width","WIDTH",0,200,100,1,"%"}, {"low","LOW BYPASS",20,2000,120,.4f,"Hz"},
          {"output","OUTPUT",-24,12,0,1,"dB"}, {}, {}, {}}}, "MONO CHECK", "mono",
        {{"Natural Space","Vocal Halo","Wide Atmosphere","Bass Protected"}},
        {{{100,120,0,0,0,0},{65,220,0,0,0,0},{170,180,-2,0,0,0},{90,450,0,0,0,0}}}
    };
    static const Profile flanger {
        "APEX Flux Flanger", "Flux", "STEREO FLANGER", "APEX::FluxFlanger", "Modulation", 0x41584646, 6,
        {{{"rate","RATE",.02f,10,.25f,.35f,"Hz"}, {"depth","DEPTH",0,100,60,1,"%"},
          {"delay","DELAY",.2f,10,2,.6f,"ms"}, {"feedback","FEEDBACK",-90,90,35,1,"%"},
          {"mix","MIX",0,100,40,1,"%"}, {"output","OUTPUT",-24,12,0,1,"dB"}}}, nullptr, nullptr,
        {{"Gentle Sweep","Jet Stream","Hollow Motion","Slow Drift"}},
        {{{.25f,60,2,35,40,0},{.18f,90,3,75,50,-3},{.7f,50,1,-65,50,-2},{.05f,85,5,40,35,0}}}
    };
    static const Profile click {
        "APEX De-click", "De-click", "SHORT IMPULSE REPAIR", "APEX::DeClick", "Restoration", 0x41584443, 4,
        {{{"sensitivity","SENSITIVITY",0,100,50,1,"%"}, {"width","MAX CLICK",.02f,1,.5f,.6f,"ms"},
          {"amount","REPAIR",0,100,100,1,"%"}, {"output","OUTPUT",-24,12,0,1,"dB"}, {}, {}}},
        "CLICKS ONLY", "difference",
        {{"Vocal Cleanup","Gentle Repair","Digital Clicks","Short Pops"}},
        {{{50,.5f,100,0,0,0},{25,.25f,75,0,0,0},{65,.08f,100,0,0,0},{65,1,100,0,0,0}}}
    };
    static const Profile chorus {
        "APEX Bloom Chorus", "Bloom", "THREE VOICE CHORUS", "APEX::BloomChorus", "Modulation", 0x41584243, 6,
        {{{"rate","RATE",.02f,6,.6f,.35f,"Hz"}, {"depth","DEPTH",0,100,40,1,"%"},
          {"delay","DELAY",8,30,16,1,"ms"}, {"width","STEREO",0,100,75,1,"%"},
          {"mix","MIX",0,100,35,1,"%"}, {"output","OUTPUT",-24,12,0,1,"dB"}}}, nullptr, nullptr,
        {{"Soft Bloom","Vocal Ensemble","Lush Keys","Slow Shimmer"}},
        {{{.6f,40,16,75,35,0},{.8f,30,18,85,25,0},{.35f,65,22,100,50,-1},{.12f,80,25,90,40,-1}}}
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
    int getNumPrograms() override { return 4; }
    int getCurrentProgram() override { return program.load(std::memory_order_relaxed); }
    void setCurrentProgram(int p) override {
        if(p<0 || p>=4) return;
        const auto& spec=profile(K);
        for(int i=0;i<spec.controls;++i) { auto* param=state.getParameter(spec.control[size_t(i)].id);
            param->setValueNotifyingHost(param->convertTo0to1(spec.presets[size_t(p)][size_t(i)])); }
        if(spec.optionId) state.getParameter(spec.optionId)->setValueNotifyingHost(0);
        program.store(p,std::memory_order_relaxed);
    }
    const juce::String getProgramName(int p) override { return p>=0&&p<4?profile(K).presetNames[size_t(p)]:""; }
    void changeProgramName(int,const juce::String&) override {}
    bool modified() const noexcept {
        const auto& spec=profile(K);const int p=program.load(std::memory_order_relaxed);
        for(int i=0;i<spec.controls;++i) if(std::abs(read(i)-spec.presets[size_t(p)][size_t(i)])>.0001f)return true;
        return optionRaw && optionRaw->load()>=.5f;
    }
    void getStateInformation(juce::MemoryBlock& data) override {
        auto tree=state.copyState();tree.setProperty("program",program.load(std::memory…3684 tokens truncated…:Reverie::Processor::kPluginName;
        if (fileOrIdentifier == APEX::TuneLive::Processor::kFileOrIdentifier)
            return APEX::TuneLive::Processor::kPluginName;
        if (fileOrIdentifier == APEX::TuneLive::Processor::kTrackingIdentifier)
            return APEX::TuneLive::Processor::kTrackingName;
        if (fileOrIdentifier == apex::v3::native::Processor::identifier)
            return "APEX Live Tune V3";
        return {};
    }

    bool pluginNeedsRescanning (const juce::PluginDescription&) override
    {
        return false; // intrinsic; never stale
    }

    bool doesPluginStillExist (const juce::PluginDescription& desc) override
    {
        for (auto kind : {APEX::EssentialFX::Kind::Wide, APEX::EssentialFX::Kind::Flanger,
                          APEX::EssentialFX::Kind::DeClick, APEX::EssentialFX::Kind::Chorus})
            if (APEX::EssentialFX::isDescription(desc, kind)) return true;
        return APEX::G10::G10NativePluginFormat::isG10Description (desc)
            || APEX::C4::C4NativePluginFormat::isC4Description (desc)
            || APEX::ParametricEQ::NativePluginFormat::isDescription (desc)
            || (desc.uniqueId == APEX::Compressor::OptoProcessor::kUniqueId
                && desc.pluginFormatName.equalsIgnoreCase(kFormatName)
                && desc.fileOrIdentifier == APEX::Compressor::OptoProcessor::kFileOrIdentifier)
            || (desc.uniqueId == APEX::PrecisionC3::Processor::kUniqueId
                && desc.pluginFormatName.equalsIgnoreCase(kFormatName)
                && desc.fileOrIdentifier == APEX::PrecisionC3::Processor::kFileOrIdentifier)
            || (desc.uniqueId == APEX::Limiter::Processor::kUniqueId
                && desc.pluginFormatName.equalsIgnoreCase(kFormatName)
                && desc.fileOrIdentifier == APEX::Limiter::Processor::kFileOrIdentifier)
            || (desc.uniqueId == APEX::Gate::Processor::kUniqueId && desc.pluginFormatName.equalsIgnoreCase(kFormatName) && desc.fileOrIdentifier == APEX::Gate::Processor::kFileOrIdentifier)
            || (desc.uniqueId == APEX::Delay::Processor::kUniqueId
                && desc.pluginFormatName.equalsIgnoreCase(kFormatName)
                && desc.fileOrIdentifier == APEX::Delay::Processor::kFileOrIdentifier)
            || (desc.uniqueId == APEX::Reverie::Processor::kUniqueId
                && desc.pluginFormatName.equalsIgnoreCase(kFormatName)
                && desc.fileOrIdentifier == APEX::Reverie::Processor::kFileOrIdentifier)
            || (desc.uniqueId == APEX::Preamp::Processor::kUniqueId && desc.pluginFormatName.equalsIgnoreCase(kFormatName) && desc.fileOrIdentifier == APEX::Preamp::Processor::kFileOrIdentifier)
            || (desc.uniqueId == APEX::DeEsser::Processor::kUniqueId && desc.pluginFormatName.equalsIgnoreCase(kFormatName) && desc.fileOrIdentifier == APEX::DeEsser::Processor::kFileOrIdentifier)
            || isTuneLiveDescription (desc) || isEvo6Description(desc);
    }

    bool canScanForPlugins() const override { return false; }
    bool isTrivialToScan() const override { return true; }

    juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool, bool) override
    {
        return {};
    }

    juce::FileSearchPath getDefaultLocationsToSearch() override
    {
        return {};
    }

    bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override
    {
        return false; // synchronous, message-thread safe
    }

protected:
    void createPluginInstance (const juce::PluginDescription& description,
                               double initialSampleRate,
                               int initialBufferSize,
                               PluginCreationCallback callback) override
    {
        if (callback == nullptr)
            return;

        std::unique_ptr<juce::AudioPluginInstance> instance;
        juce::String error;

        try
        {
            if ((instance = APEX::EssentialFX::create(description)) != nullptr) {}
            else if (APEX::C4::C4NativePluginFormat::isC4Description (description))
                instance = std::make_unique<APEX::C4::C4Processor>();
            else if (APEX::G10::G10NativePluginFormat::isG10Description (description))
                instance = std::make_unique<APEX::G10::G10Processor>();
            else if (APEX::ParametricEQ::NativePluginFormat::isDescription (description))
                instance = std::make_unique<APEX::ParametricEQ::Processor>();
            else if (description.uniqueId == APEX::Compressor::OptoProcessor::kUniqueId
                && description.pluginFormatName.equalsIgnoreCase(kFormatName)
                && description.fileOrIdentifier == APEX::Compressor::OptoProcessor::kFileOrIdentifier)
                instance = std::make_unique<APEX::Compressor::OptoProcessor>();
            else if (description.uniqueId == APEX::PrecisionC3::Processor::kUniqueId
                && description.pluginFormatName.equalsIgnoreCase(kFormatName)
                && description.fileOrIdentifier == APEX::PrecisionC3::Processor::kFileOrIdentifier)
                instance = std::make_unique<APEX::PrecisionC3::Processor>();
            else if (description.uniqueId == APEX::Limiter::Processor::kUniqueId
                && description.pluginFormatName.equalsIgnoreCase(kFormatName)
                && description.fileOrIdentifier == APEX::Limiter::Processor::kFileOrIdentifier)
                instance = std::make_unique<APEX::Limiter::Processor>();
            else if (description.uniqueId == APEX::Preamp::Processor::kUniqueId && description.pluginFormatName.equalsIgnoreCase(kFormatName) && description.fileOrIdentifier == APEX::Preamp::Processor::kFileOrIdentifier)
                instance = std::make_unique<APEX::Preamp::Processor>();
            else if (description.uniqueId == APEX::DeEsser::Processor::kUniqueId && description.pluginFormatName.equalsIgnoreCase(kFormatName) && description.fileOrIdentifier == APEX::DeEsser::Processor::kFileOrIdentifier)
                instance = std::make_unique<APEX::DeEsser::Processor>();
            else if (description.uniqueId == APEX::Gate::Processor::kUniqueId && description.pluginFormatName.equalsIgnoreCase(kFormatName) && description.fileOrIdentifier == APEX::Gate::Processor::kFileOrIdentifier)
                instance = std::make_unique<APEX::Gate::Processor>();
            else if (description.uniqueId == APEX::Delay::Processor::kUniqueId
                && description.pluginFormatName.equalsIgnoreCase(kFormatName)
                && description.fileOrIdentifier == APEX::Delay::Processor::kFileOrIdentifier)
                instance = std::make_unique<APEX::Delay::Processor>();
            else if (description.uniqueId == APEX::Reverie::Processor::kUniqueId
                && description.pluginFormatName.equalsIgnoreCase(kFormatName)
                && description.fileOrIdentifier == APEX::Reverie::Processor::kFileOrIdentifier)
                instance = std::make_unique<APEX::Reverie::Processor>();
            else if (isEvo6Description(description) || isTuneLiveDescription(description))
                instance = std::make_unique<apex::v3::native::Processor>();
            else
                error = "Not an APEX native plugin (identifier="
                    + description.fileOrIdentifier + ").";

            if (instance != nullptr)
                instance->setRateAndBufferSizeDetails (initialSampleRate, initialBufferSize);
        }
        catch (...)
        {
            instance.reset();
            error = "APEX native plugin creation failed.";
        }

        callback (std::move (instance), error);
    }
};

} // namespace DAW
