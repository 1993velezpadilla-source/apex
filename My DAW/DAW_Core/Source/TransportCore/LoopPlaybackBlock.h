#pragma once
#include "TransportController.h"
#include "../SoundEngineCore/PlaylistLoopSegmentPlan.h"

namespace DAW {
// Render spans in device order. The normal AudioEngine advances the transport after each span.
template<class Render>
void renderPlaybackBlock(TransportController* transport, int frames, bool allowLoop, Render&& render)
{
    int offset = 0;
    do
    {
        const auto epoch = transport ? transport->playlistTransportEpoch() : 0u;
        const auto position = transport ? transport->getPosition() : 0;
        const int remaining = frames - offset;
        if (remaining <= 0 || !transport || !allowLoop || !transport->isPlaying() || !transport->isLooping())
        {
            render(offset, remaining, position);
            return;
        }
        const auto range = transport->getLoopRange();
        if (range.first < 0 || range.second <= range.first || position < 0
            || (position < range.second && range.second - position >= remaining))
        {
            render(offset, remaining, position);
            return;
        }
        auto plan = SoundEngine::PlaylistLoopSegmentPlan::make(position, remaining, true,
                                                               range.first, range.second, remaining);
        SoundEngine::PlaylistLoopSegmentPlan::Segment slice;
        while (plan.next(slice))
        {
            if (slice.offset == 0 && position >= range.second)
                transport->tryAdvancePlayback(position, slice.position, epoch);
            render(offset, slice.count, transport->getPosition());
            offset += slice.count;
            // A command inside a short loop slice changes where the next
            // boundary falls. Only replan the unrendered suffix. Each pass
            // consumes at least one frame even under continuous scrubbing.
            if (offset < frames && transport->playlistTransportEpoch() != epoch)
                break;
        }
    } while (offset < frames);
}
}
