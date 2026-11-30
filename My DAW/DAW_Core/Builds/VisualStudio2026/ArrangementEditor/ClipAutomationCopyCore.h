#pragma once
#include "../../../Source/AutomationCore/AutomationLaneCore.h"
#include <limits>
#include <vector>

namespace ArrangementEditor
{
    // Detached, one-time transformation: absolute lane points and region
    // origins move with the clip; region-local points keep their exact shape.
    inline juce::ValueTree remapClipAutomation(const juce::ValueTree& source,
        const juce::String& oldId, const juce::String& newId,
        const juce::String& oldTrack, const juce::String& newTrack,
        int64_t delta, const std::vector<std::pair<juce::String,juce::String>>& pluginMap)
    {
        if (!source.isValid() || !source.hasType("ClipAutomationSnapshot")
            || source.getProperty("clipId").toString()!=oldId
            || oldId.isEmpty() || newId.isEmpty() || oldTrack.isEmpty() || newTrack.isEmpty())
            return {};
        auto result=source.createCopy();
        result.setProperty("clipId",newId,nullptr);
        auto shift=[delta](juce::ValueTree node,const char* key)->bool
        {
            if (!node.hasProperty(key)) return false;
            const auto value=(int64_t)(juce::int64)node.getProperty(key);
            if (value<0 || (delta<0 && (delta==std::numeric_limits<int64_t>::min() || value< -delta))
                || (delta>0 && value>std::numeric_limits<int64_t>::max()-delta)) return false;
            node.setProperty(key,(juce::int64)(value+delta),nullptr);
            return true;
        };
        for(int i=0;i<result.getNumChildren();++i)
        {
            auto child=result.getChild(i);
            if (child.getProperty("trackId").toString()!=oldTrack) return {};
            auto parameter=child.getProperty("parameterId").toString();
            bool matched=false;
            if (DAW::AutomationLaneCore::tryExtractClipIdFromParameterId(parameter)==oldId)
            {
                const auto prefix=juce::String("clip.")+oldId;
                if (!parameter.startsWith(prefix)) return {};
                parameter=juce::String("clip.")+newId+parameter.substring(prefix.length());
                matched=true;
            }
            for(const auto& mapping:pluginMap)
            {
                if(mapping.first.isEmpty() || mapping.second.isEmpty()) return {};
                const auto token=juce::String(".")+mapping.first+".";
                if(parameter.contains(token))
                {
                    parameter=parameter.replaceFirstOccurrenceOf(token,juce::String(".")+mapping.second+".");
                    matched=true;
                    break;
                }
            }
            if(!matched) return {};
            child.setProperty("parameterId",parameter,nullptr);
            child.setProperty("trackId",newTrack,nullptr);
            if(child.hasType("AutomationLane"))
            {
                for(int j=0;j<child.getNumChildren();++j)
                {
                    auto point=child.getChild(j);
                    if(!point.hasType("Point") || !shift(point,"timeSamples")) return {};
                    point.setProperty("position",point.getProperty("timeSamples"),nullptr);
                }
            }
            else if(child.hasType("AutomationClipRegion"))
            {
                if(!shift(child,"startSample")) return {};
                const auto start=(int64_t)(juce::int64)child.getProperty("startSample");
                const auto length=(int64_t)(juce::int64)child.getProperty("lengthSamples");
                if(length<=0 || start>std::numeric_limits<int64_t>::max()-length) return {};
                child.setProperty("regionId",juce::Uuid().toString(),nullptr);
            }
            else return {};
        }
        return result;
    }
}
