#pragma once
#include "PlaylistIdentityRenderSnapshot.h"
#include "PlaylistSnapshotTransition.h"

namespace DAW::SoundEngine
{
// Staged pre-track identity-only transition. The caller owns distinct,
// already allocated stereo scratch buffers per parallel worker. This must
// not replace the production renderer for unsupported tracks/attachments.
struct PlaylistIdentityTransitionRender final
{
    using Reader=PlaylistTransitionReader<PlaylistIdentityRenderSnapshot>;
    static bool addTrackBlock(const Reader::Block& block,const TrackID& track,
        int64_t position,juce::AudioBuffer<float>& out,
        juce::AudioBuffer<float>& oldScratch,juce::AudioBuffer<float>& newScratch) noexcept
    {
        if(!block.to || block.count<=0 || position<0
            || position>std::numeric_limits<int64_t>::max()-block.count
            || out.getNumChannels()!=2 || out.getNumSamples()<block.count)return false;
        if(!block.transitioning())
            return block.to->addTrackBlock(track,position,block.count,out);
        const int count=block.count;
        if(&out==&oldScratch || &out==&newScratch || &oldScratch==&newScratch
            || oldScratch.getNumChannels()!=2 || newScratch.getNumChannels()!=2
            || oldScratch.getNumSamples()<count || newScratch.getNumSamples()<count)return false;
        const int oldCount=std::min(count,block.frames-block.offset);
        oldScratch.clear(0,oldCount);newScratch.clear(0,count);
        if(!block.from->addTrackBlock(track,position,oldCount,oldScratch)
            || !block.to->addTrackBlock(track,position,count,newScratch))return false;
        for(int ch=0;ch<2;++ch)
        {
            auto* dst=out.getWritePointer(ch);
            const auto* old=oldScratch.getReadPointer(ch);
            const auto* next=newScratch.getReadPointer(ch);
            for(int i=0;i<oldCount;++i)
                dst[i]+=PlaylistTransitionCurve::mix(old[i],next[i],block.weightAt(i));
            for(int i=oldCount;i<count;++i)dst[i]+=next[i];
        }
        return true;
    }
};
}
