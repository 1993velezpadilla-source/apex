#pragma once

namespace apex_oboe {

// Called only under MainComponent's admitted audio callback, on a grouped
// standard-mixer delivery. The already published RT views retain old
// generations on the control thread. Never query editable lanes or take a
// track lock here. Keep live input and automation at their original cadence.
template<class Core, class LaneStore>
bool canGroupPlayback(Core& core, const LaneStore& ppq, bool writingAutomation) noexcept
{
    auto& transport = core.getTransport();
    if (!transport.isPlaying() || transport.isRecording() || transport.isLooping()
        || core.getRecordingEngine().isRecording() || writingAutomation)
        return false;

    const auto& tracks = core.getTrackManager();
    for (int i = 0, count = tracks.getNumTracks(); i < count; ++i)
    {
        const auto* track = tracks.getTrack(i);
        if (!track || track->isArmed() || track->isMonitoring())
            return false;
    }
    const auto legacy = core.getAutomationManager().getSnapshotPublisher().get();
    if (!legacy || !legacy->lanes.empty())
        return false;
    const auto native = ppq.getEffectiveLaneSnapshotRT();
    return !native || native->empty();
}

} // namespace apex_oboe
