#pragma once
#include <JuceHeader.h>
#include "../UICore/ApexSelectionSheet.h"

namespace DAW
{
class PluginPickerSheet final
{
    static juce::String effectType(const juce::PluginDescription& d)
    {
        if (d.pluginFormatName != "APEX Native") return {};
        static constexpr struct { const char* id; const char* type; } effects[] = {
            {"APEX::AutoKey", "Key & BPM detector"},
            {"APEX::BloomChorus", "Stereo chorus"},
            {"APEX::BubblegumDelay", "Stereo delay"},
            {"APEX::BubblegumLimiter", "Peak limiter"},
            {"APEX::CrestRepair", "De-clipper"},
            {"APEX::DeClick", "Click repair"},
            {"APEX::DeEsser", "De-esser"},
            {"APEX::FluxFlanger", "Stereo flanger"},
            {"APEX::G10", "Graphic EQ"},
            {"APEX::HaloWide", "Stereo widener"},
            {"APEX::LiveTuneV3", "Real-time pitch correction"},
            {"APEX::Opto2A", "Optical compressor"},
            {"APEX::ParametricEQ", "Parametric EQ"},
            {"APEX::Preamp", "Mic preamp"},
            {"APEX::PrecisionC3", "Compressor"},
            {"APEX::PrecisionG", "Noise gate"},
            {"APEX::ReverieReverb", "Algorithmic reverb"},
            {"APEX::RoomLift", "De-reverb"},
            {"APEX::StillVoice", "Noise reduction"},
            {"APEX::TuneLive", "Real-time pitch correction"},
            {"APEX::VocalTune", "Capture playback to edit pitch"},
            {"APEX::TuneLiveTracking", "Real-time pitch correction"},
            {"APEX::C4", "Compressor"},
        };
        for (const auto& effect : effects)
            if (d.fileOrIdentifier == effect.id) return effect.type;
        return d.category;
    }
    using Descriptions = std::vector<juce::PluginDescription>;
    using Choice = UI::ApexSelectionSheet::Choice;
    static constexpr int clipEditorId = -1;

    static std::vector<Choice> buildChoices(Descriptions& descriptions, bool vocalTune)
    {
        std::stable_sort(descriptions.begin(),descriptions.end(),[](const auto& a,const auto& b){
            const bool an=a.pluginFormatName.containsIgnoreCase("APEX"),bn=b.pluginFormatName.containsIgnoreCase("APEX");
            return an!=bn ? an : a.name.compareIgnoreCase(b.name)<0;
        });
        std::vector<UI::ApexSelectionSheet::Choice> choices;
        for(std::size_t i=0;i<descriptions.size();++i)
        {
            const auto& d=descriptions[i];
            auto detail = d.manufacturerName+"  /  "+d.pluginFormatName;
           #if JUCE_IOS && JUCE_PLUGINHOST_AU
            if (d.pluginFormatName == "AudioUnit")
                detail = "AUv3  /  " + d.manufacturerName;
           #endif
            const auto type = effectType(d);
            if (type.isNotEmpty()) detail += "  /  " + type;
            auto name = d.name;
            if (d.pluginFormatName == "APEX Native")
            {
                if (d.fileOrIdentifier == "APEX::LiveTuneV3") name = "APEX Live Tune V3";
                if (d.fileOrIdentifier == "APEX::VocalTune") name = "APEX Vocal Tune (Transfer)";
            }
            choices.push_back({(int)i+1,name,detail,
                               d.pluginFormatName.containsIgnoreCase("APEX")});
        }
        if (vocalTune)
            choices.insert(choices.begin(), {clipEditorId, "APEX Vocal Tune (Clips)", "APEX  /  APEX Native  /  Clip pitch editor", true});
        return choices;
    }
public:
    // Return false for an unchanged snapshot. The sheet can follow registrations
    // without enumerating the system or copying every plugin on each timer tick.
    using Reload = std::function<bool(bool, juce::String&, Descriptions&)>;
    template<class Scanner>
    static Reload trackReload(juce::Component& owner, Scanner& scanner)
    {
       #if JUCE_IOS && JUCE_PLUGINHOST_AU
        return [anchor=juce::Component::SafePointer<juce::Component>(&owner), &scanner,
                revision=scanner.iosAudioUnitRevision()]
               (bool force, juce::String& summary, Descriptions& descriptions) mutable
        {
            if (!anchor) return false;
            // LaunchServices may notify us before the AU appears, or omit a
            // notification when the container has never been launched. Check
            // the throttled registry before comparing the displayed revision.
            scanner.refreshIOSAudioUnits(force);
            if (!force && revision == scanner.iosAudioUnitRevision()) return false;
            const auto updated = scanner.getKnownPlugins().getTypes();
            descriptions.assign(updated.begin(), updated.end());
            summary = scanner.iosAudioUnitSummary();
            revision = scanner.iosAudioUnitRevision();
            return true;
        };
       #else
        juce::ignoreUnused(owner, scanner);
        return {};
       #endif
    }

    static void show(juce::Component& anchor,const juce::Array<juce::PluginDescription>& catalog,
                     std::function<void(const juce::PluginDescription&)> selected,
                     std::function<void()> vocalTune = {}, Reload reload = {})
    {
        // A tab refresh must replace the descriptions and the visible rows
        // together. The row ID must still point to the same AU when selected.
        auto descriptions = std::make_shared<Descriptions>(catalog.begin(), catalog.end());
        auto choices = buildChoices(*descriptions, bool(vocalTune));
        UI::ApexSelectionSheet::RefreshExternal refresh;
        if (reload)
            refresh = [descriptions, reload=std::move(reload), hasVocal=bool(vocalTune)]
                (bool force, juce::String& summary, std::vector<Choice>& rows) {
                if (!reload(force, summary, *descriptions)) return false;
                rows = buildChoices(*descriptions, hasVocal);
                return true;
            };
        UI::ApexSelectionSheet::show(anchor,"ADD EFFECT",std::move(choices),
            [descriptions,selected=std::move(selected),vocalTune=std::move(vocalTune)](int id){
                if (id == clipEditorId && vocalTune) { vocalTune(); return; }
                if(id>0&&id<=(int)descriptions->size()&&selected)selected((*descriptions)[(std::size_t)id-1]);
            },0,true,false,nullptr,false,std::move(refresh));
    }
};
}
