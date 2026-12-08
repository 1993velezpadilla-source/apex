#pragma once
#include "PlaylistTrackSynchronizer.h"
#include "PlaylistCallbackAudit.h"

namespace DAW::SoundEngine
{
// Owned by AudioEngine for one explicitly selected diagnostic track.
// Construct and destroy only after the existing device callback gate
// drains. The engine owns the audit separately; declaration/destruction
// order must retire this controller before the audit. No audible route.
class PlaylistAuditSession final
{
public:
    using Sync=PlaylistTrackSynchronizer;
    using Status=Sync::Status;
    PlaylistAuditSession(const Track& track,ClipManager& clips,
                         const AudioFileManager& files,PlaylistCallbackAudit& audit)
        :sync_(track,clips,files),audit_(audit)
    {
        audit_.suspend();
    }
    ~PlaylistAuditSession(){audit_.suspend();}
    PlaylistAuditSession(const PlaylistAuditSession&)=delete;
    PlaylistAuditSession& operator=(const PlaylistAuditSession&)=delete;

    template<class Proof>
    Status tick(uint64_t revision,double rate,bool stable,Proof&& proof)
    {
        // A changed input must suspend the diagnostic before the capture
        // attempt, not merely after an invalid/deferred result.
        if(!stable || !sync_.matchesCurrent(revision,rate))
            suspendOnce();
        const auto status=sync_.tick(revision,rate,stable,
                                     std::forward<Proof>(proof),audit_);
        if(status==Status::Published)
        {
            enabled_=audit_.resume();
            if(!enabled_)return Status::Suspended;
        }
        else if(status!=Status::Idle)
            suspendOnce();
        return status;
    }

    void invalidate() noexcept
    {
        suspendOnce();
        sync_.invalidate();
    }
    bool current() const noexcept{return enabled_ && sync_.current();}
private:
    void suspendOnce() noexcept
    {
        if(enabled_)
        {
            audit_.suspend();
            enabled_=false;
        }
    }
    Sync sync_;
    PlaylistCallbackAudit& audit_;
    bool enabled_=false;
};
}
