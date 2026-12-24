#pragma once

#include <JuceHeader.h>

#if JUCE_IOS && JUCE_PLUGINHOST_AU

#include "../../../../Apple/AudioUnitRegistry.h"
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace DAW {

// The iOS component registry is authoritative. Keep extension metadata in the
// live browser list only so uninstalls cannot leave stale entries on disk.
// JUCE's findAllTypesForFile creates instances and skips AUv3 on the message
// thread. Read component metadata here and defer loading until insert/restore.
class IOSAudioUnitCatalog
{
public:
    int refresh(juce::KnownPluginList& known, bool force)
    {
        auto* messages = juce::MessageManager::getInstanceWithoutCreating();
        if (messages == nullptr || !messages->isThisTheMessageThread())
        {
            jassertfalse;
            return 0;
        }

        if (!force && juce::Time::getMillisecondCounterHiRes() < nextRefreshMs_)
            return lastCount_;

        std::map<juce::String, juce::PluginDescription> installed;
        std::set<std::tuple<OSType, OSType, OSType>> seen;
        const int oldInstruments = instrumentCount_, oldMidi = midiCount_;
        instrumentCount_ = midiCount_ = 0;
        auto collect = [&](const ios::AudioUnitRegistration& unit, AudioComponent component)
        {
            const auto& info = unit.description;
            // An incomplete identity would turn the restore query into a
            // wildcard and could load a different extension into the slot.
            if (!info.componentType || !info.componentSubType || !info.componentManufacturer)
                return;
            // iOS exposes third-party Audio Units through extensions. Some
            // registries return a description without the v3 bit. Exclude the
            // built-in Apple units, not third-party effects with missing flags.
            if (info.componentManufacturer == kAudioUnitManufacturer_Apple
                && (info.componentFlags & kAudioComponentFlag_IsV3AudioUnit) == 0)
                return;
            if (!seen.emplace(info.componentType, info.componentSubType, info.componentManufacturer).second)
                return;
            switch (info.componentType)
            {
                case kAudioUnitType_Effect:
                case kAudioUnitType_MusicEffect:
                case kAudioUnitType_Panner:
                {
                    // AVFAudio can publish a description before its label.
                    // Use the matching Core Audio name for live searches.
                    if (!component && unit.name.isEmpty())
                        component = AudioComponentFindNext(nullptr, &info);
                    auto d = describe(unit, component);
                    installed.emplace(d.fileOrIdentifier, d);
                    break;
                }
                case kAudioUnitType_MusicDevice:
                case kAudioUnitType_Generator: ++instrumentCount_; break;
                case kAudioUnitType_MIDIProcessor: ++midiCount_; break;
                default: break;
            }
        };
        for (const auto& unit : ios::registeredAudioUnits())
            collect(unit, nullptr);
       #if TARGET_OS_SIMULATOR
        ++scanCount_;
        avEffectCount_ = static_cast<int>(installed.size());
        coreEffectCount_ = 0;
       #endif
        // Keep AVFAudio's broad snapshot and explicitly enumerate the three
        // supported insert types in Core Audio, including music effects.
        // The wildcard also retains instruments, MIDI and generators for the
        // summary. Deduplicate all results by the complete component identity.
        constexpr OSType queries[] { kAudioUnitType_Effect, kAudioUnitType_MusicEffect,
                                     kAudioUnitType_Panner, 0 };
        for (const auto type : queries)
        {
            AudioComponentDescription query {};
            query.componentType = type;
            AudioComponent component = nullptr;
            while ((component = AudioComponentFindNext(component, &query)) != nullptr)
            {
                ios::AudioUnitRegistration unit;
                if (AudioComponentGetDescription(component, &unit.description) != noErr)
                    continue;
               #if TARGET_OS_SIMULATOR
                if (type && unit.description.componentManufacturer != kAudioUnitManufacturer_Apple)
                    ++coreEffectCount_;
               #endif
                collect(unit, component);
            }
        }

        // Do not clear the native APEX entries or trigger a browser rebuild
        // every time a search finds the same extensions.
        const auto count = static_cast<int>(installed.size());
        bool changed = oldInstruments != instrumentCount_ || oldMidi != midiCount_ || count != lastCount_;
        for (const auto& prior : known.getTypes())
        {
            if (prior.pluginFormatName != juce::AudioUnitPluginFormat::getFormatName())
                continue;

            auto it = installed.find(prior.fileOrIdentifier);
            if (it != installed.end() && prior.isDuplicateOf(it->second)
                && prior.name == it->second.name && prior.version == it->second.version
                && prior.manufacturerName == it->second.manufacturerName)
                installed.erase(it);
            else
            {
                known.removeType(prior);
                changed = true;
            }
        }
        for (const auto& item : installed)
            known.addType(item.second);
        if (changed || !installed.empty()) ++revision_;

        nextRefreshMs_ = juce::Time::getMillisecondCounterHiRes() + 1000.0;
        lastCount_ = count;
        return count;
    }

    juce::uint64 revision() const noexcept { return revision_; }

   #if TARGET_OS_SIMULATOR
    // Observe the production scan without forcing a refresh from the probe.
    juce::String probeSummary() const
    {
        return "scans " + juce::String(scanCount_) + " / AV FX " + juce::String(avEffectCount_)
            + " / Core third-party FX " + juce::String(coreEffectCount_);
    }
   #endif

    juce::String summary() const
    {
        return juce::String(lastCount_) + " AUv3 FX   /   " + juce::String(instrumentCount_)
            + " instruments or generators   /   " + juce::String(midiCount_) + " MIDI";
    }

private:
    int instrumentCount_ = 0, midiCount_ = 0;
    double nextRefreshMs_ = 0.0;
    int lastCount_ = 0;
    juce::uint64 revision_ = 0;
   #if TARGET_OS_SIMULATOR
    int scanCount_ = 0, avEffectCount_ = 0, coreEffectCount_ = 0;
   #endif

    // Preserve all four characters, including padding spaces, for JUCE's
    // AudioUnit identifier parser and for sessions shared between devices.
    static juce::String fourCC(OSType code)
    {
        juce::String result;
        for (int shift = 24; shift >= 0; shift -= 8)
            result += juce::String::charToString(static_cast<juce::juce_wchar>((code >> shift) & 0xffu));
        return result;
    }

    static juce::PluginDescription describe(const ios::AudioUnitRegistration& unit, AudioComponent component)
    {
        const auto& info = unit.description;
        const bool panner = info.componentType == kAudioUnitType_Panner;
        juce::PluginDescription d;
        d.pluginFormatName = juce::AudioUnitPluginFormat::getFormatName();
        d.category = panner ? "Panner" : "Effect";
        const auto subtype = fourCC(info.componentSubType);
        const auto vendor = fourCC(info.componentManufacturer);
        d.fileOrIdentifier = panner ? "AudioUnit:Panners/" : "AudioUnit:Effects/";
        d.fileOrIdentifier << fourCC(info.componentType) << "," << subtype << "," << vendor;
        d.uniqueId = d.deprecatedUid = static_cast<int>(info.componentType
                                                      ^ info.componentSubType
                                                      ^ info.componentManufacturer);
        d.lastInfoUpdateTime = juce::Time::getCurrentTime();

        d.name = unit.name;
        d.manufacturerName = unit.vendor;
        d.version = unit.version;
        CFStringRef label = nullptr;
        if (component && AudioComponentCopyName(component, &label) == noErr && label != nullptr)
        {
            d.name = juce::String::fromCFString(label).trim();
            CFRelease(label);
        }
        if (d.name.containsChar(':'))
        {
            const auto prefix = d.name.upToFirstOccurrenceOf(":", false, false).trim();
            if (d.manufacturerName.isEmpty()) d.manufacturerName = prefix;
            if (prefix.equalsIgnoreCase(d.manufacturerName))
                d.name = d.name.fromFirstOccurrenceOf(":", false, false).trim();
        }
        if (d.manufacturerName.isEmpty()) d.manufacturerName = vendor;
        if (d.name.isEmpty()) d.name = subtype;
        d.descriptiveName = d.name;

        UInt32 version = 0;
        if (component && d.version.isEmpty() && AudioComponentGetVersion(component, &version) == noErr)
            d.version << static_cast<int>(version >> 16) << "."
                      << static_cast<int>((version >> 8) & 0xffu) << "."
                      << static_cast<int>(version & 0xffu);

        // Channel counts remain unknown until an instance negotiates its buses.
        return d;
    }
};

} // namespace DAW
#endif
