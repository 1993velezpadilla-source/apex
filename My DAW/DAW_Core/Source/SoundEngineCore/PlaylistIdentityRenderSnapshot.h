#pragma once
#include "PlaylistSnapshotExchange.h"
#include "ApexClipGainFadeCore.h"
#include "ApexSourceReadContractCore.h"
#include "ApexIdentityFallbackReadPlanCore.h"
#include "../ClipCore/Clip.h"
#include "../AudioEngineCore/AudioFileManager.h"
#include <cmath>
#include <limits>
#include <vector>

namespace DAW::SoundEngine
{
// Experimental identity-only pre-track render descriptor. Construct on the
// message thread; the immutable snapshot owns the PCM handle. Neither a
// live Clip* nor a cache lookup is needed by the read path. The caller
// MUST establish attachment/smoothing eligibility before capture; unknown
// is rejected. Not a replacement for the full AudioEngine renderer.
class PlaylistIdentityRenderDescriptor final
{
public:
    struct Eligibility
    {
        bool attachmentsAbsent=false;
        bool steadyGainAndPan=false;
    };
    static std::unique_ptr<const PlaylistIdentityRenderDescriptor> capture(
        const AudioClip& clip,AudioFileManager::CachedAudioHandle pcm,
        double projectRate,Eligibility eligibility)
    {
        if(!eligibility.attachmentsAbsent || !eligibility.steadyGainAndPan
            || !pcm || !std::isfinite(projectRate) || projectRate<=0
            || !std::isfinite(pcm->sampleRate) || pcm->sampleRate<=0
            || clip.getTimePitchMode()==TimePitchModeIds::Resample
            || clip.getTimeStretch()!=1.0f || clip.getPitch()!=0.0f
            || clip.getFineTuneCents()!=0.0f || clip.getFormantSemitones()!=0.0f
            || clip.getPreserveFormants() || clip.isPeakNormalizeActive()
            || pcm->hasReversibleNormalization() || clip.getAutoCrossfadeState().hasAnyRange()
            || !std::isfinite(clip.getGain()) || !std::isfinite(clip.getClipPan()))
            return {};
        const auto& audio=pcm->getBufferRef();
        const auto start=clip.getStartPosition(),length=clip.getLength();
        const auto fi=clip.getFadeInLength(),fo=clip.getFadeOutLength();
        const auto ratio=pcm->sampleRate/projectRate;
        if(start<0 || length<=0 || length>std::numeric_limits<int>::max()
            || start>std::numeric_limits<int64_t>::max()-length
            || fi<0 || fo<0 || fi>length || fo>length
            || audio.getNumChannels()<1 || audio.getNumChannels()>2 || audio.getNumSamples()<=0
            || !std::isfinite(ratio) || ratio<=0
            || ratio*static_cast<double>(length)>=std::numeric_limits<int>::max())return {};
        const auto bounds=ApexSourceReadContractCore::makeSourceBounds(clip.getSourceOffset(),
            clip.getSourceStartSample(),clip.getSourceEndSample(),audio.getNumSamples());
        if(!bounds.valid || bounds.sourceStartBound<0)return {};
        // Private construction and unique ownership prevent mutable aliasing
        // of the descriptor itself. CachedAudio PCM must follow the cache's
        // immutable publication contract.
        auto next=std::unique_ptr<PlaylistIdentityRenderDescriptor>(new PlaylistIdentityRenderDescriptor);
        next->id_=clip.getID();next->track_=clip.getTrackID();next->lane_=clip.getPlaylistId();
        next->start_=start;next->length_=static_cast<int>(length);
        next->first_=bounds.sourceStartBound;next->last_=bounds.sourceEndBound;
        next->ratio_=ratio;next->gain_=clip.getGain();
        next->fadeIn_=static_cast<int>(fi);next->fadeOut_=static_cast<int>(fo);
        next->inCurve_=clip.getFadeInCurve();next->outCurve_=clip.getFadeOutCurve();
        next->reversed_=clip.isReversed();next->muted_=clip.isMuted();
        ApexClipGainFadeCore::panGains(clip.getClipPan(),clip.hasBakedStereoMix(),
            next->panLeft_,next->panRight_);
        next->pcm_=std::move(pcm);
        return next;
    }
    const ClipID& id() const noexcept{return id_;}
    const TrackID& track() const noexcept{return track_;}
    const juce::String& lane() const noexcept{return lane_;}
    int64_t start() const noexcept{return start_;}
    int length() const noexcept{return length_;}

    // Add to a preallocated stereo buffer at its local block origin.
    // No allocation, lock, ownership change or mutable Clip read here.
    // This is steady-state identity PCM, not a transition/crossfade policy.
    bool addBlock(int64_t position,int count,juce::AudioBuffer<float>& out) const noexcept
    {
        if(position<0 || count<=0 || position>std::numeric_limits<int64_t>::max()-count
            || out.getNumChannels()!=2 || out.getNumSamples()<count)return false;
        if(muted_)return true;
        const auto readPlan=ApexSourceReadContractCore::makeReadPlan(position,count,start_,length_);
        if(!readPlan.intersects)return true;
        const auto& source=pcm_->getBufferRef();
        auto* left=out.getWritePointer(0);auto* right=out.getWritePointer(1);
        const auto* srcL=source.getReadPointer(0);
        const auto* srcR=source.getReadPointer(source.getNumChannels()-1);
        for(int i=0;i<readPlan.count;++i)
        {
            const auto read=ApexIdentityFallbackReadPlanCore::makeReadPlan(readPlan.engineClipOffset,
                i,ratio_,reversed_,first_,last_,source.getNumSamples());
            if(!read.valid)continue;
            const auto fade=ApexClipGainFadeCore::fade(read.posInClip,length_,fadeIn_,fadeOut_,inCurve_,outCurve_);
            const auto index=static_cast<int>(read.sourceIndex);
            const auto l=ApexClipGainFadeCore::mixIdentitySample(srcL[index],gain_,panLeft_,fade);
            const auto r=ApexClipGainFadeCore::mixIdentitySample(srcR[index],gain_,panRight_,fade);
            if(!std::isfinite(l) || !std::isfinite(r))continue;
            left[readPlan.bufferStart+i]+=l;right[readPlan.bufferStart+i]+=r;
        }
        return true;
    }
private:
    PlaylistIdentityRenderDescriptor()=default;
    ClipID id_;TrackID track_;juce::String lane_;
    AudioFileManager::CachedAudioHandle pcm_;
    int64_t start_=0,first_=0,last_=0;
    int length_=0,fadeIn_=0,fadeOut_=0,inCurve_=0,outCurve_=0;
    double ratio_=1.0;
    float gain_=1.0f,panLeft_=1.0f,panRight_=1.0f;
    bool reversed_=false,muted_=false;
};

// Message-thread assembly only. Publish a whole generation, never a
// partially captured replacement. No production callback integration yet.
struct PlaylistIdentityRenderSnapshot final
{
    uint64_t generation=0;
    std::vector<std::unique_ptr<const PlaylistIdentityRenderDescriptor>> clips;
    bool addTrackBlock(const TrackID& track,int64_t position,int count,
        juce::AudioBuffer<float>& out) const noexcept
    {
        if(position<0 || count<=0 || position>std::numeric_limits<int64_t>::max()-count
            || out.getNumChannels()!=2 || out.getNumSamples()<count)return false;
        for(const auto& clip:clips)
            if(clip && clip->track()==track && !clip->addBlock(position,count,out))return false;
        return true;
    }
};
}
