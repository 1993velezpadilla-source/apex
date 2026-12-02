#pragma once
#include "PlaylistIdentityRenderSnapshot.h"

namespace DAW::SoundEngine
{
// Control-thread staging only. The supplied list MUST be the complete,
// stable track enumeration in legacy render order. Capture while the
// project/clip/cache state is stable; this helper does not acquire the clip
// manager lock or grant permission to edit during playback.
struct PlaylistTrackCapture final
{
    using Snapshot=PlaylistIdentityRenderSnapshot;
    using Descriptor=PlaylistIdentityRenderDescriptor;
    enum class Failure { None, InvalidContext, InvalidClip, DuplicateClip,
                         UnsupportedClip, MissingPCM, UnprovenEligibility };
    struct Result
    {
        std::unique_ptr<const Snapshot> snapshot;
        Failure failure=Failure::None;
        explicit operator bool() const noexcept { return snapshot!=nullptr; }
    };
    static constexpr int maxTrackClips=1024;
    template<class Proof>
    static Result capture(const TrackID& track,const juce::Array<Clip*>& completeTrack,
                          const AudioFileManager& files,double rate,uint64_t generation,
                          Proof&& proof)
    {
        if(track.isEmpty() || !std::isfinite(rate) || rate<=0 ||
           generation==0 || completeTrack.size()>maxTrackClips)
            return {nullptr,Failure::InvalidContext};
        auto next=std::make_unique<Snapshot>();
        next->generation=generation;
        next->clips.reserve(static_cast<std::size_t>(completeTrack.size()));
        juce::StringArray seen;
        for(auto* clip:completeTrack)
        {
            if(!clip || clip->getTrackID()!=track || clip->getID().isEmpty())
                return {nullptr,Failure::InvalidClip};
            if(seen.contains(clip->getID()))
                return {nullptr,Failure::DuplicateClip};
            seen.add(clip->getID());
            // Match the production clip loop before inspecting DSP state:
            // hidden alternate takes and muted clips contribute no audio.
            if(clip->isMuted() || !clip->isPlaylistAudible())continue;
            const auto* audio=dynamic_cast<const AudioClip*>(clip);
            if(!audio)return {nullptr,Failure::UnsupportedClip};
            const auto eligibility=proof(*audio);
            if(!eligibility.attachmentsAbsent || !eligibility.steadyGainAndPan)
                return {nullptr,Failure::UnprovenEligibility};
            auto pcm=files.getCachedAudioSnapshot(audio->getID());
            if(!pcm)return {nullptr,Failure::MissingPCM};
            auto descriptor=Descriptor::capture(*audio,std::move(pcm),rate,eligibility);
            if(!descriptor)return {nullptr,Failure::UnsupportedClip};
            next->clips.push_back(std::move(descriptor));
        }
        // Never return a partially captured generation. Empty is legitimate
        // only if the complete input has no audible clips.
        return {std::unique_ptr<const Snapshot>(std::move(next)),Failure::None};
    }
};
}
