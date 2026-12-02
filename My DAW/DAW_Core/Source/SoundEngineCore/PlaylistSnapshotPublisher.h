#pragma once
#include "PlaylistTrackCapture.h"

namespace DAW::SoundEngine
{
// Single control-thread publisher for one project/track lifetime. The
// caller supplies monotonic committed edit revisions and invokes flush from
// its control tick, never the audio callback. Configure/destroy only when
// the downstream audit lifetime is stable. No audible activation here.
class PlaylistSnapshotPublisher final
{
public:
    using Capture=PlaylistTrackCapture;
    using Snapshot=Capture::Snapshot;
    enum class Stage { Ready, InvalidCapture, StaleRevision };
    enum class Flush { Idle, Published, Deferred, StaleRevision };

    Stage stage(uint64_t revision,Capture::Result captured) noexcept
    {
        if(revision==0 || revision<=latestRevision_)
            return Stage::StaleRevision;
        latestRevision_=revision;
        // A newer committed edit supersedes an unpublished older snapshot,
        // even when capture of the newer edit fails.
        pending_.reset();
        if(!captured || captured.failure!=Capture::Failure::None ||
           captured.snapshot->generation!=revision)
            return Stage::InvalidCapture;
        pending_=std::move(captured.snapshot);
        return Stage::Ready;
    }

    template<class Sink>
    Flush flush(uint64_t currentRevision,Sink& sink) noexcept
    {
        if(currentRevision<latestRevision_)return Flush::StaleRevision;
        if(currentRevision>latestRevision_)
        {
            // The caller observed a more recent project state before it
            // could capture it. Never publish the now-stale pending edit.
            pending_.reset();
            // Do not advance latestRevision_ here: capture for this newer
            // revision must still be allowed when the state becomes stable.
            return Flush::StaleRevision;
        }
        if(!pending_)return Flush::Idle;
        // Sink contract: consumes ownership only on successful publish.
        // One attempt per control tick, no spin/wait and no RT allocation.
        if(!sink.publish(pending_))return Flush::Deferred;
        publishedRevision_=currentRevision;
        return Flush::Published;
    }

    uint64_t latestRevision() const noexcept{return latestRevision_;}
    uint64_t publishedRevision() const noexcept{return publishedRevision_;}
    bool hasPending() const noexcept{return pending_!=nullptr;}
private:
    uint64_t latestRevision_=0,publishedRevision_=0;
    std::unique_ptr<const Snapshot> pending_;
};
}
