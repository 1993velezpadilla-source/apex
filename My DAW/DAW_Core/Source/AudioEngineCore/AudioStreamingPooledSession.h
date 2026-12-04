#pragma once
#include "AudioStreamingResourceManager.h"

namespace DAW {
// Research-only session. Create/destroy off audio callback; caller must
// detach render owner and stop/join worker before destruction. No lease
// operations or refcount changes on the callback or disk worker.
class AudioStreamingPooledSession final
{
public:
    using Manager=AudioStreamingResourceManager;
    using Controller=AudioStreamingPrefetchCore;
    using Input=Manager::Input;
    static constexpr std::size_t decodeFloats=AudioStreamingCacheCore::maxFrames*2u;
    static constexpr std::size_t outputFloats=Controller::maxCallback*2u;
    static constexpr std::size_t totalFloats=Controller::pcmFloats+decodeFloats+outputFloats;
    static_assert(totalFloats*sizeof(float)==Manager::Admission::streamPcmBytes,"PCM budget layout");
    // Key identifies a unique playback session, not just a file path.
    static std::unique_ptr<AudioStreamingPooledSession> create(
        Manager& pool,std::uint64_t key,const Input& input)
    {
        auto lease=pool.acquireStreamExclusive(key,input);
        if(!lease)return {};
        return std::unique_ptr<AudioStreamingPooledSession>(
            new AudioStreamingPooledSession(std::move(lease)));
    }
    AudioStreamingPooledSession(const AudioStreamingPooledSession&)=delete;
    AudioStreamingPooledSession& operator=(const AudioStreamingPooledSession&)=delete;
    Controller& controller() noexcept{return controller_;}
    float* decodeLeft() noexcept{return pcm_+Controller::pcmFloats;}
    float* decodeRight() noexcept{return decodeLeft()+AudioStreamingCacheCore::maxFrames;}
    float* outputLeft() noexcept{return pcm_+Controller::pcmFloats+decodeFloats;}
    float* outputRight() noexcept{return outputLeft()+Controller::maxCallback;}
private:
    explicit AudioStreamingPooledSession(Manager::Lease lease)
        :lease_(std::move(lease)),pcm_(lease_.data()),
         controller_(pcm_,Controller::pcmFloats){}
    Manager::Lease lease_; // destroyed after controller
    float* const pcm_;
    Controller controller_;
};
}
