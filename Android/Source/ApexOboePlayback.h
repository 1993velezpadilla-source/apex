#pragma once
#include <atomic>

namespace apex_oboe {

// Each project has its own counter. The control thread owns membership,
// including restored tracks and Undo. The device callback reads only the
// atomic count, never the mutable track list or a retiring track pointer.
class LiveTracks
{
public:
    bool any() const noexcept { return count.load(std::memory_order_acquire) != 0; }

    class Membership
    {
    public:
        Membership() = default;
        Membership(const Membership&) = delete;
        Membership& operator=(const Membership&) = delete;
        ~Membership() { set(false); }

        void attach(LiveTracks& tracks, bool active) noexcept
        {
            set(false);
            owner = &tracks;
            set(active);
        }

        void set(bool active) noexcept
        {
            if (owner == nullptr || counted == active) return;
            counted = active;
            owner->count.fetch_add(active ? 1 : -1, std::memory_order_release);
        }
    private:
        LiveTracks* owner = nullptr;
        bool counted = false;
    };

private:
    std::atomic<int> count{0};
};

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

    if (core.getTrackManager().hasLiveTracksRT())
        return false;
    const auto legacy = core.getAutomationManager().getSnapshotPublisher().get();
    if (!legacy || !legacy->lanes.empty())
        return false;
    const auto native = ppq.getEffectiveLaneSnapshotRT();
    return !native || native->empty();
}

} // namespace apex_oboe
