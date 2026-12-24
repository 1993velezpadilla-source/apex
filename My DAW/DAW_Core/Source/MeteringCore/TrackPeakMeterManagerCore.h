#pragma once
#include "../TrackCore/Track.h"

namespace DAW {

// Message-thread facade. Resolve by stable ID on each read so project
// restore, deletion and late creation of Master cannot leave stale taps.
class TrackPeakMeterManagerCore
{
public:
    void setTracks(TrackManager* tracks) noexcept { tracks_ = tracks; }

    void watch(const TrackID& id)
    {
        if (id != current_)
        {
            if (auto* old = find(current_)) old->setWatching(false);
            current_ = id;
        }
        if (auto* meter = find(id)) meter->setWatching(true);
    }

    TrackPeakMeterStateCore::Snapshot getMeterSnapshot(const TrackID& id, float elapsed = 0.f) const
    {
        if (auto* meter = find(id))
        {
            if (id == current_) meter->setWatching(true);
            return meter->read(elapsed);
        }
        return {};
    }

    void resetPeakHold(const TrackID& id)
    {
        if (auto* meter = find(id)) meter->resetHold();
    }

    bool hasTrack(const TrackID& id) const { return find(id) != nullptr; }

private:
    TrackPeakMeterStateCore* find(const TrackID& id) const
    {
        if (tracks_ && id.isNotEmpty())
            if (auto* track = tracks_->getTrack(id))
                return &track->trackLens();
        return nullptr;
    }
    TrackManager* tracks_ = nullptr;
    TrackID current_;
};
} // namespace DAW
