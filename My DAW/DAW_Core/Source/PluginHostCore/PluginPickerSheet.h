#pragma once
#include <JuceHeader.h>
#include "../UICore/ApexSelectionSheet.h"

namespace DAW
{
class PluginPickerSheet final
{
public:
    static void show(juce::Component& anchor,const juce::Array<juce::PluginDescription>& catalog,
                     std::function<void(const juce::PluginDescription&)> selected)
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
            choices.push_back({(int)i+1,d.name,d.manufacturerName+"  /  "+d.pluginFormatName,
                               d.pluginFormatName.containsIgnoreCase("APEX")});
        }
        UI::ApexSelectionSheet::show(anchor,"ADD EFFECT",std::move(choices),
            [descriptions=std::move(descriptions),selected=std::move(selected)](int id){
                if(id>0&&id<=(int)descriptions.size()&&selected)selected(descriptions[(std::size_t)id-1]);
            },0,true);
    }
};
}
