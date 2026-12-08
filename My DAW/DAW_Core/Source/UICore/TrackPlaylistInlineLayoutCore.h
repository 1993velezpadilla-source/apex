#pragma once
#include <JuceHeader.h>
#include "MobilePanelGeometry.h"
#include <limits>

namespace DAW
{
// Geometry for a single track unfolded into virtual, NON-routing take lanes.
// Physical tracks keep their original indices and the RT playback graph
// remains untouched. Only the UI coordinate-to-physical-track projection
// changes. Gap is inserted after the owning track's main band.
struct TrackPlaylistInlineLayoutCore final
{
    // Bound only by integer UI coordinates; all recorded takes remain reachable.
    static constexpr int maxTakeRows = std::numeric_limits<int>::max() / 300 - 1;
    static constexpr int minTakeHeight = 40;
    static constexpr int maxTakeHeight = 300;
    // Keep each virtual take proportional to the parent's native vertical
    // zoom; 40px minimum preserves accessible buttons/selection gestures.
    static int takeHeightForTrackHeight(int trackHeight) noexcept
    {
        return juce::jlimit(minTakeHeight, maxTakeHeight,
            juce::roundToInt(66.0 * (double)juce::jmax(1, trackHeight) / 80.0));
    }

    static int topOfLane(int physicalLaneIndex, int trackHeight,
                         int expandedLaneIndex, int expandedPixels, int headerHeight = 80) noexcept
    {
        return mobile::physicalLaneTop(physicalLaneIndex, trackHeight,
                                       expandedLaneIndex, expandedPixels, headerHeight);
    }

    static int laneAtY(int contentY, int trackHeight,
                       int expandedLaneIndex, int expandedPixels, int headerHeight = 80) noexcept
    {
        return mobile::physicalLaneAtY(contentY, trackHeight,
                                       expandedLaneIndex, expandedPixels, headerHeight);
    }

    static int takeY(int expandedLaneIndex, int trackHeight, int headerHeight = 80) noexcept
    {
        return topOfLane(expandedLaneIndex + 1, trackHeight, -1, 0, headerHeight);
    }
};
// Reuse the platform-neutral transport tap gate, but also bind a tap to
// the original stable playlist ID (same button in a different row is unsafe).
struct TrackPlaylistTouchTap final
{
    mobile::PhoneTransportTapState gate;
    juce::String lane;
    bool active() const noexcept
    {
        return gate.activeCount>0 || gate.overflowCount>0 || gate.untrackedOverflow;
    }
    void begin(const juce::String& id,int control,int source)
    {
        if(!active()) lane=id;
        gate.begin(control,source);
    }
    void cancel() noexcept { gate.eligible=false; if(active()) gate.blocked=true; }
    void move(int source,int dx,int dy) noexcept { gate.move(source,dx,dy); }
    bool release(const juce::String& id,int control,int source,int dx,int dy)
    {
        if(id!=lane) cancel();
        const bool result=gate.release(source,control,dx,dy);
        if(!active()) lane.clear();
        return result;
    }
};
// Batch selection is deliberately independent of a highlighted audio phrase.
// Both desktop modifier clicks and touch selection mode use stable lane IDs.
struct TrackPlaylistBatchSelection final
{
    juce::StringArray ids;
    juce::String anchor;
    bool mode=false;

    void clear() { ids.clear(); anchor.clear(); mode=false; }
    void prune(const juce::StringArray& eligible)
    {
        for(int i=ids.size()-1;i>=0;--i)
            if(!eligible.contains(ids[i])) ids.remove(i);
        if(!eligible.contains(anchor)) anchor.clear();
    }
    void toggle(const juce::String& id,const juce::StringArray& eligible,bool range)
    {
        prune(eligible);
        if(!eligible.contains(id)) return;
        if(range && anchor.isNotEmpty())
        {
            const int a=eligible.indexOf(anchor), b=eligible.indexOf(id);
            for(int i=juce::jmin(a,b);i<=juce::jmax(a,b);++i)
                ids.addIfNotAlreadyThere(eligible[i]);
        }
        else
        {
            if(ids.contains(id)) ids.removeString(id);
            else ids.add(id);
            anchor=id;
        }
    }
};

} // namespace DAW
