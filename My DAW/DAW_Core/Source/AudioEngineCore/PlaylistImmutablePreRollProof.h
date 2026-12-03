#pragma once
#include "AudioFileManager.h"
#include "../SoundEngineCore/ApexPitchTimeInputPlanCore.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/ClipIndependentPitchCore.h"
#include <array>
#include <cmath>
#include <limits>

namespace DAW {

// QA only: capture on the control side while the clip metadata is stable.
// The cache handle owns PCM, not a clip object or a callback scratch pointer.
// Global cache revision is deliberately conservative. No RT destruction or
// cross-thread publication contract is implied by this isolated proof.
struct PlaylistImmutablePreRollProof {
    AudioFileManager::CachedAudioHandle source;
    std::uint64_t sourceRevision=0;
    int64_t sourceStart=0,sourceEnd=0,engineOffset=0;
    bool reversed=false;
    int frames=0;
    ArrangementEditor::ClipPitchProcessParams parameters{};
    std::array<float,512> ramp{};
    int rampLength=0;

    bool capture(const AudioFileManager& manager,const ClipID& clipId,
                 int64_t start,int64_t end,int64_t offset,bool reverse,
                 int outputFrames,const ArrangementEditor::ClipPitchProcessParams& p)
    {
        // Fail closed, including on recapture after a previously valid job.
        source.reset();rampLength=0;
        const auto before=manager.getChangeGeneration();
        auto handle=manager.getCachedAudioSnapshot(clipId);
        const auto after=manager.getChangeGeneration();
        if(!handle||before!=after||start<0||end<=start||offset<0
           ||end>handle->getBufferRef().getNumSamples()||outputFrames<=0||outputFrames>512
           ||p.channels!=2||handle->getBufferRef().getNumChannels()<2
           ||p.pitchRampLength<0||p.pitchRampLength>outputFrames
           ||(p.pitchRampLength>0&&!p.pitchRampData)
           ||!std::isfinite(p.stretchRatio)||p.stretchRatio<0.1||p.stretchRatio>10.0
           ||!std::isfinite(p.pitchSemitones)||!std::isfinite(p.fineTuneCents)
           ||!std::isfinite(p.formantSemitones)
           ||offset>std::numeric_limits<int>::max()/10)return false;
        for(int i=0;i<p.pitchRampLength;++i)
        {
            const float v=p.pitchRampData[i];
            if(!std::isfinite(v))return false;
            ramp[static_cast<std::size_t>(i)]=v;
        }
        source=std::move(handle);sourceRevision=after;
        sourceStart=start;sourceEnd=end;engineOffset=offset;reversed=reverse;frames=outputFrames;
        parameters=p;parameters.pitchRampData=nullptr;parameters.pitchRampLength=0;
        parameters.startupSeekProfileForTests=nullptr;parameters.startupPreRollSamples=0;
        rampLength=p.pitchRampLength;
        return true;
    }
    bool isCurrent(const AudioFileManager& manager) const noexcept {
        return source && sourceRevision==manager.getChangeGeneration();
    }
    ArrangementEditor::ClipPitchProcessParams params() const noexcept {
        auto p=parameters;
        p.pitchRampData=rampLength?ramp.data():nullptr;p.pitchRampLength=rampLength;
        return p;
    }
    // Destination capacity is supplied by the caller; reject truncation.
    // Same input plan and cubic interpolation as the independent render path.
    bool read(int preRoll,int lead,juce::AudioBuffer<float>& dest,
              SoundEngine::PitchTimeInputPlan& plan) const noexcept
    {
        if(!source||preRoll<0||lead<0||dest.getNumChannels()<2
           ||preRoll>dest.getNumSamples()||preRoll>std::numeric_limits<int>::max()-5120
           ||lead>std::numeric_limits<int>::max()/4)return false;
        plan=SoundEngine::ApexPitchTimeInputPlanCore::makeInputPlan(
            frames,engineOffset,static_cast<float>(parameters.stretchRatio),
            dest.getNumSamples(),lead,preRoll);
        if(plan.safeInputSamples-preRoll!=plan.inputSamplesNeeded)return false;
        const auto position=SoundEngine::ApexPitchTimeInputPlanCore::makeSourcePositionPlan(
            reversed,sourceStart,sourceEnd,plan.inputClipOffset);
        const double last=position.srcPosBase+(plan.safeInputSamples-1)*position.srcStep;
        if(std::min(position.srcPosBase,last)<std::numeric_limits<int>::min()+2.0
           ||std::max(position.srcPosBase,last)>std::numeric_limits<int>::max()-2.0)return false;
        for(int ch=0;ch<2;++ch)
        {
            const auto* src=source->getBufferRef().getReadPointer(ch);
            auto* dst=dest.getWritePointer(ch);
            const auto safe=[&](int i) noexcept {return i>=sourceStart&&i<sourceEnd?src[i]:0.f;};
            for(int s=0;s<plan.safeInputSamples;++s)
            {
                const double pos=position.srcPosBase+double(s)*position.srcStep;
                const int i=static_cast<int>(std::floor(pos));
                const float frac=static_cast<float>(pos-i);
                const float y0=safe(i-1),y1=safe(i),y2=safe(i+1),y3=safe(i+2);
                const float c0=y1,c1=0.5f*(y2-y0);
                const float c2=y0-2.5f*y1+2.0f*y2-0.5f*y3;
                const float c3=0.5f*(y3-y0)+1.5f*(y1-y2);
                dst[s]=((c3*frac+c2)*frac+c1)*frac+c0;
            }
        }
        return true;
    }
};

} // namespace DAW
