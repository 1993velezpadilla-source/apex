#pragma once
#include "AudioStreamingPooledSession.h"
#include <cstring>

namespace DAW {
// Experimental bounded raw identity source, NOT the production mixer.
// A single render owner controls this adapter and its session's controller.
// The worker only services cache requests. All setup and destruction happen
// off callback; detach and join before freeing the session.
// No whole-file resident dependency, no implicit silence/repeated samples
// on failure. Caller must decide transport policy when unavailable.
class AudioStreamingWindowedSourceCore final
{
public:
    using Session=AudioStreamingPooledSession;
    using Position=Session::Controller::Position;
    static constexpr int maxFrames=Session::Controller::maxCallback;
    static constexpr std::size_t recoveryPcmBytes=2u*maxFrames*sizeof(float);
    enum class Route {invalid,stream,recovery,unavailable};
    struct Result {Route route=Route::invalid;int frames=0,missing=0,failed=0,padded=0;bool integrityFault=false;};
    explicit AudioStreamingWindowedSourceCore(Session& session,Position length) noexcept
        :session_(session),length_(length){}
    AudioStreamingWindowedSourceCore(const AudioStreamingWindowedSourceCore&)=delete;
    AudioStreamingWindowedSourceCore& operator=(const AudioStreamingWindowedSourceCore&)=delete;

    // Called quiescently from verified immutable reference PCM before
    // eviction, or after independently verified recovery. Never take a
    // pointer to the original source; own only a bounded stereo window.
    bool stageRecoveryQuiescent(Position start,int count,const float* l,const float* r) noexcept
    {
        if(!valid(start,count)||!l||!r)return false;
        std::copy_n(l,count,backupL_.data());std::copy_n(r,count,backupR_.data());
        backupStart_=start;backupCount_=count;
        return true;
    }
    void clearRecoveryQuiescent() noexcept{backupCount_=0;}
    bool integrityFault()const noexcept{return integrityFault_;}
    bool prepareSeek(Position start) noexcept
    {return !integrityFault_&&valid(start,1)&&session_.controller().prepareSeek(start);}
    bool ready(Position start,int count) noexcept
    {return !integrityFault_&&valid(start,count)&&session_.controller().seekReady(start,count);}

    bool prepareRange(Position start,int count)noexcept
    {return !integrityFault_&&validRange(start,count)&&session_.controller().prepareRange(start,count);}
    bool requestRange(Position start,int count)noexcept
    {return !integrityFault_&&validRange(start,count)&&session_.controller().requestRange(start,count);}
    bool readyRange(Position start,int count)noexcept
    {return !integrityFault_&&validRange(start,count)&&session_.controller().readyRange(start,count);}

    // Destination planes must be disjoint, caller-owned and at least count
    // floats; must not alias any internal session/recovery buffers.
    // All-or-nothing publication: invalid/unavailable leave output untouched.
    Result read(Position start,int count,float* l,float* r,int capacity,bool prepared=false) noexcept
    {
        if(!valid(start,count)||!l||!r||l==r||capacity<count)return {};
        auto* sl=session_.outputLeft();auto* sr=session_.outputRight();
        const auto d=integrityFault_?Session::Controller::RenderResult{}:
            (prepared?session_.controller().readPrepared(start,count,sl,sr,maxFrames):
                      session_.controller().render(start,count,sl,sr,maxFrames));
        if(d.valid&&!d.missing&&!d.failed&&!d.padded)
        {
            // If independent reference is still available for this exact
            // window, reject even a complete but corrupted decode.
            if(!covers(start,count)||equalBackup(start,count,sl,sr))
            {
                std::copy_n(sl,count,l);std::copy_n(sr,count,r);
                return {Route::stream,count,0,0,0};
            }
            // A known bad decoded page may persist in the prefetch cache.
            // Never resume this session, even after clearing the backup.
            integrityFault_=true;
        }
        if(covers(start,count))
        {
            const auto offset=int(start-backupStart_);
            std::copy_n(backupL_.data()+offset,count,l);
            std::copy_n(backupR_.data()+offset,count,r);
            return {Route::recovery,count,d.missing,d.failed,d.padded,integrityFault_};
        }
        return {Route::unavailable,0,d.missing,d.failed,d.padded,integrityFault_};
    }
private:
    bool validRange(Position start,int count)const noexcept
    {return start>=0&&count>0&&count<=Session::Controller::pageFrames&&start<length_&&count<=length_-start;}
    bool valid(Position start,int count)const noexcept
    {return start>=0&&count>0&&count<=maxFrames&&start<length_&&count<=length_-start;}
    bool covers(Position start,int count)const noexcept
    {
        return backupCount_>0&&start>=backupStart_&&
            start-backupStart_<=backupCount_&&count<=backupCount_-(start-backupStart_);
    }
    bool equalBackup(Position start,int count,const float* l,const float* r)const noexcept
    {
        const auto offset=int(start-backupStart_);
        for(int i=0;i<count;++i)
            if(std::memcmp(l+i,backupL_.data()+offset+i,sizeof(float))!=0||
               std::memcmp(r+i,backupR_.data()+offset+i,sizeof(float))!=0)return false;
        return true;
    }
    Session& session_;
    const Position length_;
    Position backupStart_=0;
    int backupCount_=0;
    bool integrityFault_=false;
    std::array<float,maxFrames> backupL_{},backupR_{};
};
}
