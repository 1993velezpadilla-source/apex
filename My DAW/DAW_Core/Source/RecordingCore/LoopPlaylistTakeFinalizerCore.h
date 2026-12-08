#pragma once
#include "LoopPlaylistTakePlanCore.h"
#include "RecordingClipFinalizerCore.h"

namespace DAW {

// Message-thread only. This is a rollback of clip/lane metadata, not an
// atomic graph publication protocol. Never modify or delete source media.
struct LoopPlaylistTakeFinalizerCore final
{
    using Request = RecordingClipFinalizerCore::FinalizeRequest;
    using Pass = LoopPlaylistTakePlanCore::Pass;

    static std::vector<AudioClip*> finalize(const Request& req,
                                           const std::vector<Pass>& passes)
    {
        return finalizeWith(req,passes,[](const Request& part)
        { return RecordingClipFinalizerCore::finalize(part); });
    }

    // Injectable finalization boundary lets regression exercise a failure
    // after the first real clip is created. Callback must return a newly
    // created clip on success or nullptr with no remaining clip on failure.
    template<class Finalize>
    static std::vector<AudioClip*> finalizeWith(const Request& req,
                                               const std::vector<Pass>& passes,
                                               Finalize create)
    {
        std::vector<AudioClip*> result;
        if (!req.trackManager || !req.clipManager || !req.audioFiles ||
            passes.size()<2 || passes.size()>1024 || req.samplesWritten<=0)
            return result;
        auto* track=req.trackManager->getTrack(req.trackId);
        if(!track)return result;
        const auto canonical=LoopPlaylistTakePlanCore::make(req.startPosition,
            req.loopStart,req.loopEnd,req.samplesWritten,req.autoLoopPlaylists);
        if(canonical.size()!=passes.size())return result;
        for(std::size_t i=0;i<passes.size();++i)
        {
            const auto& a=canonical[i];const auto& b=passes[i];
            if(a.sourceStart!=b.sourceStart || a.length!=b.length ||
               a.timelineStart!=b.timelineStart)return result;
        }
        if(RecordingClipFinalizerCore::verifiedFrameCount(req.outputFile,req.sampleRate)
            !=req.samplesWritten)return result;

        result.reserve(passes.size());
        const auto saved=track->getPlaylistState().createCopy();
        const auto audition=track->getAuditionPlaylistId();
        ClipID firstSource;
        for(const auto& pass:passes)
        {
            auto part=req;
            part.startPosition=pass.timelineStart;
            part.samplesWritten=static_cast<int>(pass.length);
            part.sourceWindowEnabled=true;
            part.sourceStartSample=pass.sourceStart;
            part.sourceEndSample=pass.sourceStart+pass.length;
            part.playlistId=track->createPlaylist();
            part.shareExistingAudioClipId=firstSource;
            auto* clip=create(part);
            if(!clip)
            {
                for(auto* created:result)
                {
                    const auto id=created->getID();
                    req.audioFiles->unloadClip(id);
                    req.clipManager->deleteClip(id);
                }
                track->restorePlaylistState(saved);
                if(audition.isNotEmpty())track->soloPlaylistLane(audition);
                result.clear();
                return result;
            }
            if(firstSource.isEmpty())firstSource=clip->getID();
            result.push_back(clip);
        }
        return result;
    }
};

} // namespace DAW
