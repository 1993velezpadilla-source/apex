#pragma once
#include "PlaylistIdentityTransitionRender.h"
#include <atomic>
#include <cmath>

namespace DAW::SoundEngine
{
// Opt-in, single-track shadow audit. All storage is control-thread prepared.
// No output substitution. Configure/destroy only after callbacks drain;
// publish immutable complete identity-track snapshots on one control thread.
// The engine's legacy clip renderer remains the sole audible source.
class PlaylistCallbackAudit final
{
public:
    using Snapshot=PlaylistIdentityRenderSnapshot;
    using Coordinator=PlaylistTransportTransitionReader<Snapshot>;
    using Exchange=Coordinator::Exchange;
    struct Counts { uint32_t compared,transitions,rejected,mismatched; };
    PlaylistCallbackAudit(TrackID track,int capacity)
        :track_(std::move(track)),capacity_(std::max(1,capacity)),
         shadow_(2,capacity_),old_(2,capacity_),next_(2,capacity_) {}
    bool publish(std::unique_ptr<const Snapshot>& snapshot) noexcept
    {
        if(!snapshot)return false;
        for(const auto& clip:snapshot->clips)
            if(!clip || clip->track()!=track_)return false;
        return exchange_.tryPublish(snapshot);
    }
    void begin(int64_t position,int count,double rate,bool playing,bool discontinuity) noexcept
    {
        block_={};
        if(discontinuity || !playing)coordinator_.reset();
        if(!playing)return;
        if(count<=0 || count>capacity_)
        {
            coordinator_.reset();
            ++rejected_;
            return;
        }
        block_=coordinator_.beginSegment(exchange_,position,count,rate,0);
        position_=position;
    }
    void end() noexcept { block_={}; }
    void reset() noexcept { end();coordinator_.reset(); }
    void compare(const TrackID& track,int64_t position,int count,
                 const juce::AudioBuffer<float>& legacy,bool complete) noexcept
    {
        if(track!=track_ || !block_.to)return;
        if(!complete || position!=position_ || count!=block_.count ||
           legacy.getNumChannels()!=2 || legacy.getNumSamples()<count)
        { ++rejected_;return; }
        shadow_.clear(0,count);
        if(!PlaylistIdentityTransitionRender::addTrackBlock(block_,track,position,count,
                                                             shadow_,old_,next_))
        { ++rejected_;return; }
        if(block_.transitioning())
        {
            // The legacy generation can switch abruptly. Do not classify
            // the intentionally different crossfade as a parity failure.
            ++transitions_;return;
        }
        bool different=false;
        for(int ch=0;ch<2;++ch)
            for(int i=0;i<count;++i)
            {
                const float a=legacy.getSample(ch,i),b=shadow_.getSample(ch,i);
                if(!std::isfinite(a)||!std::isfinite(b)||std::abs(a-b)>1.0e-6f)
                    different=true;
            }
        ++compared_;
        if(different)++mismatched_;
    }
    Counts counts() const noexcept
    { return {compared_.load(),transitions_.load(),rejected_.load(),mismatched_.load()}; }
private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    TrackID track_;
    int capacity_;
    juce::AudioBuffer<float> shadow_,old_,next_;
    Exchange exchange_;
    Coordinator coordinator_;
    Coordinator::Block block_{};
    int64_t position_=0;
    std::atomic<uint32_t> compared_{0},transitions_{0},rejected_{0},mismatched_{0};
};
}
