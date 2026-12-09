#pragma once
#include "AudioStreamingWindowedSourceCore.h"
#include "AudioStreamingWorkerCore.h"

namespace DAW {
// Quiescent-only session creation/replacement. No operation here joins a
// worker automatically: the caller must detach and join all old owners first.
// Source identity is a caller-verified immutable revision, not a file path.
class AudioStreamingNativeRecoveryCore final
{
public:
    using Session=AudioStreamingPooledSession;
    using Source=AudioStreamingWindowedSourceCore;
    using Manager=Session::Manager;
    using Position=Source::Position;
    struct Identity
    {
        std::uint64_t revision=0;
        Position length=0;
        unsigned channels=0;
        double rate=0;
    };
    static std::unique_ptr<AudioStreamingNativeRecoveryCore> createQuiescent(
        Manager& pool,std::uint64_t key,const Identity& id,const juce::File& file)
    {
        if(!key||!id.revision||id.length<=0||(id.channels!=1&&id.channels!=2)||
           (id.rate!=44100.&&id.rate!=48000.))return {};
        auto s=Session::create(pool,key,{id.length,id.channels,true,true,false,true});
        if(!s)return {};
        auto p=std::unique_ptr<AudioStreamingNativeRecoveryCore>(
            new AudioStreamingNativeRecoveryCore(std::move(s),id));
        if(!p->decoder_.openWavPooled(file,p->session_->decodeLeft(),p->session_->decodeRight(),
            Session::Controller::Cache::maxFrames,id.length,id.channels,id.rate))return {};
        return p;
    }
    AudioStreamingNativeRecoveryCore(const AudioStreamingNativeRecoveryCore&)=delete;
    AudioStreamingNativeRecoveryCore& operator=(const AudioStreamingNativeRecoveryCore&)=delete;
    const Identity& identity()const noexcept{return identity_;}
    Source& source()noexcept{return source_;}
    // Only the disk worker calls serviceOne, never the audio callback.
    bool serviceOne()noexcept{return decoder_.serviceOne(session_->controller().cache());}
    // Research fixture access, quiescent only; no owner may use this cache
    // concurrently with the fault injection harness.
    Session::Controller::Cache& cacheQuiescent()noexcept{return session_->controller().cache();}
private:
    AudioStreamingNativeRecoveryCore(std::unique_ptr<Session> session,const Identity& id)
        :session_(std::move(session)),identity_(id),source_(*session_,id.length){}
    std::unique_ptr<Session> session_;
    const Identity identity_;
    Source source_;
    AudioStreamingWorkerCore decoder_; // destroyed before session storage
};
}
