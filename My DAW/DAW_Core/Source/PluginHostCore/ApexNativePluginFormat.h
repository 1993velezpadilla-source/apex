#pragma once
#include <JuceHeader.h>
#include "../RestorationCore/RestorationProcessor.h"
#include "../GenesisCore/GenesisProcessor.h"
#include "../VocalTuneCore/ApexTuneProcessor.h"
#include "../AutoKeyCore/ApexAutoKeyProcessor.h"
#include "../EssentialFX/ApexEssentialProcessors.h"

#include "../G10Core/G10NativePluginFormat.h"
#include "../C4Core/C4NativePluginFormat.h"
#include "../ParametricEQCore/ParametricEQNativePluginFormat.h"
#include "../CompressorCore/ApexOptoLevelerProcessor.h"
#include "../CompressorCore/ApexPrecisionCompressorProcessor.h"
#include "../LimiterCore/ApexLimiterProcessor.h"
#include "../GateCore/ApexPrecisionGateProcessor.h"
#include "../DeEsserCore/ApexDeEsserProcessor.h"
#include "../PreampCore/ApexPreampProcessor.h"
#include "../DelayCore/ApexBubblegumDelayProcessor.h"
#include "../ReverieCore/ApexReverieProcessor.h"
#include "../TuneLiveCore/ApexTuneLiveProcessor.h"
#include "../../../../Research/LiveTuneV3/Native/ApexLiveTuneV3ResearchProcessor.h"

namespace DAW {

// ============================================================================
// ApexNativePluginFormat — the ONE registered "APEX Native" format object.
//
// JUCE contract (measured defect, Phase 8): AudioPluginFormatManager keys
// formats by NAME and SILENTLY REJECTS a second format with the same name
// (jassertfalse + drop in Debug). G10 and C4 both carry the "APEX Native"
// family name, so registering two format objects left C4's format DEAD —
// C4 descriptions could never resolve through the manager ("No compatible
// plug-in format exists") and the Debug app asserted on every launch.
//
// The correct architecture per that contract: ONE format object per unique
// name. This unified format contains the whole intrinsic family (G10, C4 and
// Parametric EQ), matches descriptions by identifier, and creates the right
// processor.
// The per-plugin format classes (G10NativePluginFormat / C4NativePluginFormat)
// remain the canonical description builders and are still used by their own
// direct-format tests; this class is the host registration surface.
// ============================================================================

class ApexNativePluginFormat final : public juce::AudioPluginFormat
{
public:
    explicit ApexNativePluginFormat(APEX::AutoKey::Send send = {}, APEX::AutoKey::ApplyTempo tempo = {}, APEX::AutoKey::ApplyKey key = {}, APEX::AutoKey::TrackSetup tracks = {}) : sendAutoKey_(std::move(send)), applyAutoTempo_(std::move(tempo)), applyProjectKey_(std::move(key)), setupTracks_(std::move(tracks)) {}
    static constexpr const char* kFormatName = "APEX Native";

    std::function<void(juce::AudioProcessor*)> onVocalTuneEdited;

    // Clip entry points provide a resolved session. The FX browser uses
    // the same processor with an independent Transfer source.
    static std::unique_ptr<juce::AudioPluginInstance> createVocalTuneRegion(
        std::unique_ptr<juce::Component> view)
    {
        if (!view) return {};
        return apex::vocaltune::ApexTuneProcessor::create(std::move(view));
    }

    static juce::PluginDescription createTuneLiveDescription (
        APEX::TuneLive::Processor::Engine engine = APEX::TuneLive::Processor::Engine::Studio)
    {
        return APEX::TuneLive::Processor::descriptionFor (engine);
    }

    static bool isTuneLiveDescription (const juce::PluginDescription& desc)
    {
        using Tune = APEX::TuneLive::Processor;
        return desc.pluginFormatName.equalsIgnoreCase (kFormatName)
            && ((desc.uniqueId == Tune::kUniqueId && desc.fileOrIdentifier == Tune::kFileOrIdentifier)
                || (desc.uniqueId == Tune::kTrackingUniqueId && desc.fileOrIdentifier == Tune::kTrackingIdentifier));
    }

    static bool isEvo6Description(const juce::PluginDescription& d)
    {
        return d.pluginFormatName.equalsIgnoreCase(kFormatName)
            && d.uniqueId == apex::v3::native::Processor::uniqueId
            && d.fileOrIdentifier == apex::v3::native::Processor::identifier;
    }

    juce::String getName() const override { return kFormatName; }

    void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>& results,
                              const juce::String&) override
    {
        results.add (new juce::PluginDescription (
            APEX::G10::G10NativePluginFormat::createG10Description()));
        // C4 remains implemented for legacy project recall but is not
        // published to the plugin browser while its redesign is pending.
        results.add (new juce::PluginDescription (
            APEX::ParametricEQ::NativePluginFormat::createDescription()));
        juce::PluginDescription opto;
        APEX::Compressor::OptoProcessor optoPrototype;
        optoPrototype.fillInPluginDescription(opto);
        results.add(new juce::PluginDescription(opto));
        juce::PluginDescription precision;
        APEX::PrecisionC3::Processor precisionPrototype;
        precisionPrototype.fillInPluginDescription(precision);
        results.add(new juce::PluginDescription(precision));
        juce::PluginDescription limiter;
        APEX::Limiter::Processor limiterPrototype;
        limiterPrototype.fillInPluginDescription(limiter);
        results.add(new juce::PluginDescription(limiter));
        juce::PluginDescription gate;
        APEX::Gate::Processor gatePrototype;
        gatePrototype.fillInPluginDescription(gate);
        results.add(new juce::PluginDescription(gate));
        juce::PluginDescription delay;
        APEX::Delay::Processor delayPrototype;
        delayPrototype.fillInPluginDescription(delay);
        results.add(new juce::PluginDescription(delay));
        juce::PluginDescription reverie;
        APEX::Reverie::Processor reveriePrototype;
        reveriePrototype.fillInPluginDescription(reverie);
        results.add(new juce::PluginDescription(reverie));
        juce::PluginDescription evo6;
        apex::v3::native::Processor evo6Prototype;
        evo6Prototype.fillInPluginDescription(evo6);
        results.add(new juce::PluginDescription(evo6));
        juce::PluginDescription preamp;
        APEX::Preamp::Processor preampPrototype;
        preampPrototype.fillInPluginDescription(preamp);
        results.add(new juce::PluginDescription(preamp));
        juce::PluginDescription deEsser;
        APEX::DeEsser::Processor deEsserPrototype;
        deEsserPrototype.fillInPluginDescription(deEsser);
        results.add(new juce::PluginDescription(deEsser));
        // Append new native identities; preserve the existing catalog order.
        for (auto kind : {APEX::EssentialFX::Kind::Wide, APEX::EssentialFX::Kind::Flanger,
                          APEX::EssentialFX::Kind::DeClick, APEX::EssentialFX::Kind::Chorus})
            results.add(new juce::PluginDescription(APEX::EssentialFX::descriptionFor(kind)));
        results.add(new juce::PluginDescription(APEX::AutoKey::description()));
        for(const auto& design:APEX::Restoration::designs)
            results.add(new juce::PluginDescription(APEX::Restoration::description(design)));
        results.add(new juce::PluginDescription(APEX::Genesis::description()));
        results.add(new juce::PluginDescription(apex::vocaltune::ApexTuneProcessor::description()));
    }

    /** The manager matches on getName() AND this predicate; accept every
        intrinsic family identifier (and empty for built descriptions). */
    bool fileMightContainThisPluginType (const juce::String& fileOrIdentifier) override
    {
        for (auto kind : {APEX::EssentialFX::Kind::Wide, APEX::EssentialFX::Kind::Flanger,
                          APEX::EssentialFX::Kind::DeClick, APEX::EssentialFX::Kind::Chorus})
            if (fileOrIdentifier == APEX::EssentialFX::profile(kind).identifier) return true;
        if (fileOrIdentifier == apex::vocaltune::ApexTuneProcessor::identifier) return true;
        return fileOrIdentifier == APEX::Genesis::identifier || APEX::Restoration::find(fileOrIdentifier) || fileOrIdentifier == APEX::AutoKey::identifier || fileOrIdentifier.isEmpty()
            || fileOrIdentifier == APEX::G10::G10NativePluginFormat::createG10Description().fileOrIdentifier
            || fileOrIdentifier == APEX::C4::C4NativePluginFormat::createC4Description().fileOrIdentifier
            || fileOrIdentifier == APEX::ParametricEQ::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::Compressor::OptoProcessor::kFileOrIdentifier
            || fileOrIdentifier == APEX::PrecisionC3::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::Limiter::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::Gate::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::Preamp::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::DeEsser::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::Delay::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::Reverie::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::TuneLive::Processor::kFileOrIdentifier
            || fileOrIdentifier == APEX::TuneLive::Processor::kTrackingIdentifier
            || fileOrIdentifier == apex::v3::native::Processor::identifier;
    }

    juce::String getNameOfPluginFromIdentifier (const juce::String& fileOrIdentifier) override
    {
        for (auto kind : {APEX::EssentialFX::Kind::Wide, APEX::EssentialFX::Kind::Flanger,
                          APEX::EssentialFX::Kind::DeClick, APEX::EssentialFX::Kind::Chorus})
            if (fileOrIdentifier == APEX::EssentialFX::profile(kind).identifier)
                return APEX::EssentialFX::profile(kind).name;
        if (fileOrIdentifier == apex::vocaltune::ApexTuneProcessor::identifier) return apex::vocaltune::ApexTuneProcessor::name;
        if (fileOrIdentifier == APEX::Genesis::identifier) return APEX::Genesis::description().name;
        if(auto* d=APEX::Restoration::find(fileOrIdentifier)) return APEX::Restoration::description(*d).name;
        if (fileOrIdentifier == APEX::AutoKey::identifier) return APEX::AutoKey::description().name;
        if (fileOrIdentifier == APEX::G10::G10NativePluginFormat::createG10Description().fileOrIdentifier)
            return APEX::G10::G10NativePluginFormat::createG10Description().name;
        if (fileOrIdentifier == APEX::C4::C4NativePluginFormat::createC4Description().fileOrIdentifier)
            return APEX::C4::C4NativePluginFormat::createC4Description().name;
        if (fileOrIdentifier == APEX::ParametricEQ::Processor::kFileOrIdentifier)
            return APEX::ParametricEQ::Processor::kPluginName;
        if (fileOrIdentifier == APEX::Compressor::OptoProcessor::kFileOrIdentifier)
            return APEX::Compressor::OptoProcessor::kPluginName;
        if (fileOrIdentifier == APEX::PrecisionC3::Processor::kFileOrIdentifier)
            return APEX::PrecisionC3::Processor::kPluginName;
        if (fileOrIdentifier == APEX::Limiter::Processor::kFileOrIdentifier)
            return APEX::Limiter::Processor::kPluginName;
        if (fileOrIdentifier == APEX::Preamp::Processor::kFileOrIdentifier)
            return APEX::Preamp::Processor::kPluginName;
        if (fileOrIdentifier == APEX::DeEsser::Processor::kFileOrIdentifier)
            return APEX::DeEsser::Processor::kPluginName;
        if (fileOrIdentifier == APEX::Gate::Processor::kFileOrIdentifier)
            return APEX::Gate::Processor::kPluginName;
        if (fileOrIdentifier == APEX::Delay::Processor::kFileOrIdentifier)
            return APEX::Delay::Processor::kPluginName;
        if (fileOrIdentifier == APEX::Reverie::Processor::kFileOrIdentifier)
            return APEX::Reverie::Processor::kPluginName;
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
        if (apex::vocaltune::ApexTuneProcessor::matches(desc)) return true;
        return APEX::Genesis::matches(desc) || APEX::Restoration::match(desc) || APEX::AutoKey::matches(desc) || APEX::G10::G10NativePluginFormat::isG10Description (desc)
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
    const APEX::AutoKey::Send sendAutoKey_;
    const APEX::AutoKey::ApplyTempo applyAutoTempo_;
    const APEX::AutoKey::ApplyKey applyProjectKey_;
    const APEX::AutoKey::TrackSetup setupTracks_;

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
            if (apex::vocaltune::ApexTuneProcessor::matches(description))
            {
                auto tune = apex::vocaltune::ApexTuneProcessor::create();
                tune->onNativeEdit = onVocalTuneEdited;
                instance = std::move(tune);
            }
            else if (APEX::Genesis::matches(description)) instance=std::make_unique<APEX::Genesis::Processor>();
            else if(auto* d=APEX::Restoration::match(description)) instance=std::make_unique<APEX::Restoration::Processor>(*d);
            else if ((instance = APEX::EssentialFX::create(description)) != nullptr) {}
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
            else if (APEX::AutoKey::matches(description))
                instance = std::make_unique<APEX::AutoKey::Processor>(sendAutoKey_, applyAutoTempo_, applyProjectKey_, setupTracks_);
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
