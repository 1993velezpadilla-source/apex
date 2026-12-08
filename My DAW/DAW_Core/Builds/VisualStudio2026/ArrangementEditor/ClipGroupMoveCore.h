#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>

namespace ArrangementEditor
{
    // One translation for an entire group, never a separate clamp per clip.
    // Timeline offsets are samples so pixel quantization cannot alter gaps.
    struct ClipGroupMoveCore
    {
        struct Delta { std::int64_t samples = 0; int tracks = 0; };

        static Delta clamp(std::int64_t requestedSamples, int requestedTracks,
                           std::int64_t earliestSample, std::int64_t latestSample,
                           int firstSelectedTrack, int lastSelectedTrack,
                           int firstAllowedTrack, int lastAllowedTrack) noexcept
        {
            if (earliestSample < 0 || latestSample < earliestSample
                || firstAllowedTrack < 0 || firstSelectedTrack < firstAllowedTrack
                || lastSelectedTrack < firstSelectedTrack || lastSelectedTrack > lastAllowedTrack)
                return {};
            return {
                std::clamp(requestedSamples, -earliestSample,
                    std::numeric_limits<std::int64_t>::max() - latestSample),
                std::clamp(requestedTracks, firstAllowedTrack-firstSelectedTrack,
                    lastAllowedTrack-lastSelectedTrack)
            };
        }
    };
}
