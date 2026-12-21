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
            {"APEX::TuneLiveTracking", "Real-time pitch correction"},
            {"APEX::C4", "Compressor"},
        };
        for (const auto& effect : effects)
            if (d.fileOrIdentifier == effect.id) return effect.type;
        return d.category;
    }
public:
    static void show(juce::Component& anchor,const juce::Array<juce::PluginDescription>& catalog,
                     std::function<void(const juce::PluginDescription&)> selected,
                     std::function<void()> vocalTune = {})
    {
        // Snapshot complete descriptions. Filtering never changes the host's
        // format, identifier, UID, path, manufacturer or load authority.
        std::vector<juce::PluginDescription> descriptions(catalog.begin(),catalog.end());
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
            const auto name = d.fileOrIdentifier == "APEX::LiveTuneV3" && d.pluginFormatName == "APEX Native"
                                ? juce::String("APEX Live Tune V3") : d.name;
            choices.push_back({(int)i+1,name,detail,
                               d.pluginFormatName.containsIgnoreCase("APEX")});
        }
        const int clipEditorId = (int) descriptions.size() + 1;
        if (vocalTune)
            choices.insert(choices.begin(), {clipEditorId, "APEX Vocal Tune", "APEX  /  APEX Native  /  Clip pitch editor", true});
        UI::ApexSelectionSheet::show(anchor,"ADD EFFECT",std::move(choices),
            [descriptions=std::move(descriptions),selected=std::move(selected),
             vocalTune=std::move(vocalTune),clipEditorId](int id){
                if (id == clipEditorId && vocalTune) { vocalTune(); return; }
                if(id>0&&id<=(int)descriptions.size()&&selected)selected(descriptions[(std::size_t)id-1]);
            },0,true);
    }
};
}
