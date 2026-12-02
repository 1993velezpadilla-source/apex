#pragma once
#include "PlaylistSnapshotPublisher.h"
#include "../TrackCore/Track.h"

namespace DAW::SoundEngine
{
// One control-thread synchronizer per project/track/sink lifetime.
// The owner calls tick only after completed edits and must explicitly
// establish a quiescent, stable capture window (including attachments).
// No shipping timer or audible route is enabled by this adapter.
class PlaylistTrackSynchronizer final
{
public:
    using Publisher=PlaylistSnapshotPublisher;
    using Capture=Publisher::Capture;
    enum class Status { Idle, Published, Deferred, Suspended, InvalidCapture };
    PlaylistTrackSynchronizer(const Track& track,ClipManager& clips,
                              const AudioFileManager& files)
        :track_(track),clips_(clips),files_(files) {}

    template<class Proof,class Sink>
    Status tick(uint64_t editRevision,double rate,bool stable,Proof&& proof,Sink& sink)
    {
        // Edit revisions are monotonic within one session lifetime. A
        // delayed control tick must not re-stage or flush obsolete work.
        if(editRevision<highestEditRevision_)
        {
            if(observed_)invalidate();
            return Status::Suspended;
        }
        highestEditRevision_=editRevision;
        if(!stable || !std::isfinite(rate) || rate<=0)
        {
            // Invalidate pending work even if the source revision has not
            // changed yet: e.g. recording or an in-progress transaction.
            if(observed_)invalidate();
            return Status::Suspended;
        }
        const auto stamp=readStamp(editRevision,rate);
        if(!observed_ || !(stamp==observedStamp_))
        {
            observed_=true;
            observedStamp_=stamp;
            ++generation_;
            current_=false;
            Capture::Result captured;
            {
                const juce::ScopedLock lock(clips_.getLock());
                captured=Capture::capture(track_.getID(),clips_.getClipsOnTrack(track_.getID()),
                                          files_,rate,generation_,std::forward<Proof>(proof));
            }
            // A cache update during capture invalidates the whole candidate.
            // Never publish a mixture of unrelated PCM cache revisions.
            if(!(stamp==readStamp(editRevision,rate)))
            {
                invalidate();
                return Status::Suspended;
            }
            lastFailure_=captured.failure;
            if(publisher_.stage(generation_,std::move(captured))!=Publisher::Stage::Ready)
                return Status::InvalidCapture;
        }
        const auto result=publisher_.flush(generation_,sink);
        if(result==Publisher::Flush::Published)
        {
            // A background cache writer can race the final exchange store.
            // The managed audit is still suspended until this tick returns.
            // Reject that publication as current and recapture next tick.
            if(!(stamp==readStamp(editRevision,rate)))
            {
                invalidate();
                return Status::Suspended;
            }
            current_=true;
            return Status::Published;
        }
        if(result==Publisher::Flush::Deferred)return Status::Deferred;
        return current_?Status::Idle:Status::InvalidCapture;
    }

    // Call on explicit invalidation (e.g. attachment changes) before the
    // next tick. Already-published generations remain in the audit sink;
    // current() is a control-plane diagnostic, NOT an audible safety gate.
    void invalidate() noexcept
    {
        observed_=false;
        current_=false;
        ++generation_;
        publisher_.stage(generation_,{nullptr,Capture::Failure::InvalidContext});
    }
    bool current() const noexcept{return current_;}
    bool matchesCurrent(uint64_t edit,double rate) const noexcept
    {
        return observed_ && current_ && readStamp(edit,rate)==observedStamp_;
    }
    uint64_t publishedGeneration() const noexcept{return publisher_.publishedRevision();}
    Capture::Failure lastFailure() const noexcept{return lastFailure_;}
private:
    struct Stamp
    {
        uint64_t visibility=0,edit=0,cache=0;
        double rate=0;
        bool operator==(const Stamp& other) const noexcept
        {
            return visibility==other.visibility && edit==other.edit &&
                   cache==other.cache && rate==other.rate;
        }
    };
    Stamp readStamp(uint64_t edit,double rate) const noexcept
    {
        return {track_.playlistVisibilityRevision(),edit,files_.getChangeGeneration(),rate};
    }
    const Track& track_;
    ClipManager& clips_;
    const AudioFileManager& files_;
    Publisher publisher_;
    Stamp observedStamp_{};
    uint64_t generation_=0;
    uint64_t highestEditRevision_=0;
    bool observed_=false,current_=false;
    Capture::Failure lastFailure_=Capture::Failure::None;
};
}
