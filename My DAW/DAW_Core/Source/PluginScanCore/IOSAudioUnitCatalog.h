#pragma once

#include <JuceHeader.h>

#if JUCE_IOS && JUCE_PLUGINHOST_AU

#include <AudioToolbox/AudioToolbox.h>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace DAW {

namespace ios
{
    // AVFAudio enumerates registered extensions without creating instances.
    // The implementation lives in the iOS host's Objective-C++ translation unit.
    std::vector<AudioComponent> registeredAudioUnits();
}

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
        instrumentCount_ = midiCount_ = 0;
        auto collect = [&](AudioComponent component)
        {
            AudioComponentDescription info {};
            if (!component || AudioComponentGetDescription(component, &info) != noErr)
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
                {
                    auto d = describe(component, info);
                    installed.emplace(d.fileOrIdentifier, d);
                    break;
                }
                case kAudioUnitType_MusicDevice:
                case kAudioUnitType_Generator: ++instrumentCount_; break;
                case kAudioUnitType_MIDIProcessor: ++midiCount_; break;
                default: break;
            }
        };
        for (auto component : ios::registeredAudioUnits())
            collect(component);
        // Keep the Core Audio path too. Deduplication is by the complete
        // component identity, not a display name or an XOR of fourCCs.
        AudioComponentDescription query {};
        AudioComponent component = nullptr;
        while ((component = AudioComponentFindNext(component, &query)) != nullptr)
            collect(component);

        // Do not clear the native APEX entries or trigger a browser rebuild
        // every time a search finds the same extensions.
        const auto count = static_cast<int>(installed.size());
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
                known.removeType(prior);
        }
        for (const auto& item : installed)
            known.addType(item.second);

        nextRefreshMs_ = juce::Time::getMillisecondCounterHiRes() + 1000.0;
        lastCount_ = count;
        return count;
    }

    juce::String summary() const
    {
        return juce::String(lastCount_) + " AUv3 FX   /   " + juce::String(instrumentCount_)
            + " instruments or generators   /   " + juce::String(midiCount_) + " MIDI";
    }

private:
    int instrumentCount_ = 0, midiCount_ = 0;
    double nextRefreshMs_ = 0.0;
    int lastCount_ = 0;

    // Preserve all four characters, including padding spaces, for JUCE's
    // AudioUnit identifier parser and for sessions shared between devices.
    static juce::String fourCC(OSType code)
    {
        juce::String result;
        for (int shift = 24; shift >= 0; shift -= 8)
            result += juce::String::charToString(static_cast<juce::juce_wchar>((code >> shift) & 0xffu));
        return result;
    }

    static juce::PluginDescription describe(AudioComponent component, const AudioComponentDescription& info)
    {
        juce::PluginDescription d;
        d.pluginFormatName = juce::AudioUnitPluginFormat::getFormatName();
        d.category = "Effect";
        const auto subtype = fourCC(info.componentSubType);
        const auto vendor = fourCC(info.componentManufacturer);
        d.fileOrIdentifier = "AudioUnit:Effects/" + fourCC(info.componentType) + "," + subtype + "," + vendor;
        d.uniqueId = d.deprecatedUid = static_cast<int>(info.componentType
                                                      ^ info.componentSubType
                                                      ^ info.componentManufacturer);
        d.lastInfoUpdateTime = juce::Time::getCurrentTime();

        CFStringRef label = nullptr;
        if (AudioComponentCopyName(component, &label) == noErr && label != nullptr)
        {
            d.name = juce::String::fromCFString(label).trim();
            CFRelease(label);
            if (d.name.containsChar(':'))
            {
                d.manufacturerName = d.name.upToFirstOccurrenceOf(":", false, false).trim();
                d.name = d.name.fromFirstOccurrenceOf(":", false, false).trim();
            }
        }
        if (d.manufacturerName.isEmpty()) d.manufacturerName = vendor;
        if (d.name.isEmpty()) d.name = subtype;
        d.descriptiveName = d.name;

        UInt32 version = 0;
        if (AudioComponentGetVersion(component, &version) == noErr)
            d.version << static_cast<int>(version >> 16) << "."
                      << static_cast<int>((version >> 8) & 0xffu) << "."
                      << static_cast<int>(version & 0xffu);

        // Channel counts remain unknown until an instance negotiates its buses.
        return d;
    }
};

} // namespace DAW
#endif
