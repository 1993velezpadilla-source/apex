#pragma once
#include "TransportController.h"
#include "../SoundEngineCore/PlaylistLoopSegmentPlan.h"

namespace DAW {
// Render spans in device order. The normal AudioEngine advances the transport after each span.
template<class Render>
void renderPlaybackBlock(TransportController* transport, int frames, bool allowLoop, Render&& render)
{
    const auto position = transport ? transport->getPosition() : 0;
    if (frames <= 0 || !transport || !allowLoop || !transport->isPlaying() || !transport->isLooping())
    {
        render(0, frames, position);
        return;
    }
    const auto range = transport->getLoopRange();
    if (range.first < 0 || range.second <= range.first || position < 0
        || (position < range.second && range.second - position >= frames))
    {
        render(0, frames, position);
        return;
    }
    auto plan = SoundEngine::PlaylistLoopSegmentPlan::make(position, frames, true,
                                                           range.first, range.second, frames);
    SoundEngine::PlaylistLoopSegmentPlan::Segment slice;
    while (plan.next(slice))
    {
        if (slice.offset == 0 && position >= range.second)
            transport->setPositionFromAudioThread(slice.position);
        render(slice.offset, slice.count, transport->getPosition());
    }
}
}
