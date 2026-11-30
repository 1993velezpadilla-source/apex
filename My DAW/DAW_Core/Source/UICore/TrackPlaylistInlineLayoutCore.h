#pragma once
#include <JuceHeader.h>

namespace DAW
{
// Geometry for a single track unfolded into virtual, NON-routing take lanes.
// Physical tracks keep their original indices and the RT playback graph
// remains untouched. Only the UI coordinate-to-physical-track projection
// changes. Gap is inserted after the owning track's main band.
struct TrackPlaylistInlineLayoutCore final
{
    static constexpr int maxTakeRows = 128;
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
        const int safeHeight = juce::jmax(1, trackHeight);
        const int extra = juce::jmax(0, expandedPixels);
        return juce::jmax(0, headerHeight) + juce::jmax(0, physicalLaneIndex) * safeHeight
               + (expandedLaneIndex >= 0
                  && physicalLaneIndex > expandedLaneIndex ? extra : 0);
    }

    static int laneAtY(int contentY, int trackHeight,
                       int expandedLaneIndex, int expandedPixels, int headerHeight = 80) noexcept
    {
        const int header = juce::jmax(0, headerHeight);
        if (contentY < header)
            return -1;
        const int h = juce::jmax(1, trackHeight);
        const int extra = juce::jmax(0, expandedPixels);
        int y = contentY - header;
        if (expandedLaneIndex >= 0 && extra > 0)
        {
            const int insertedAt = (expandedLaneIndex + 1) * h;
            if (y >= insertedAt && y < insertedAt + extra)
                return -1; // a take lane is never a DIFFERENT routing track
            if (y >= insertedAt + extra)
                y -= extra;
        }
        return y / h;
    }

    static int takeY(int expandedLaneIndex, int trackHeight, int headerHeight = 80) noexcept
    {
        return topOfLane(expandedLaneIndex + 1, trackHeight, -1, 0, headerHeight);
    }
};
} // namespace DAW
