#pragma once
#include "PlaylistIdentityTransitionRender.h"
#include "PlaylistLoopSegmentPlan.h"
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
    struct Counts { uint32_t compared,transitions,rejected,mismatched,loopBoundarySkipped; };
    PlaylistCallbackAudit(TrackID track,int capacity)
        :track_(std::move(track)),capacity_(std::max(1,capacity)),
         shadow_(2,capacity_),old_(2,capacity_),next_(2,capacity_) {}
    bool publish(std::unique_ptr<const Snapshot>& snapshot) noexcept
    {
        if(!snapshot)return false;
        for(const auto& clip:snapshot->clips)
            if(!clip || clip->track()!=track_)return false;
        if(!exchange_.tryPublish(snapshot))return false;
        freshPublication_=true;
        return true;
    }
    // Single control-thread owner. A suspend invalidates prior publication
    // permission, even if suspend/resume occur between audio blocks.
    // Resume requires a successful publication AFTER the last suspension.
    void suspend() noexcept
    {
        freshPublication_=false;
        const auto previous=gate_.load(std::memory_order_relaxed);
        gate_.store((previous+2u)&~1u,std::memory_order_release);
    }
    bool resume() noexcept
    {
        if(!freshPublication_)return false;
        gate_.fetch_or(1u,std::memory_order_release);
        return true;
    }
    void begin(int64_t position,int count,double rate,bool playing,bool discontinuity,
               uint32_t transportEpoch=0) noexcept
    {
        block_={};
        const auto gate=gate_.load(std::memory_order_acquire);
        if(gate!=observedGate_ || discontinuity || !playing)
            coordinator_.reset();
        observedGate_=gate;
        if(!playing || !(gate&1u))return;
        if(count<=0 || count>capacity_)
        {
            coordinator_.reset();
            ++rejected_;
            return;
        }
        block_=coordinator_.beginSegment(exchange_,position,count,rate,transportEpoch);
        position_=position;
    }
    // Legacy graph renders one contiguous block and wraps only its cursor.
    // Never certify that PCM as a sample-accurate loop segment.
    static bool crossesLoopBoundary(int64_t position,int count,
                                    int64_t start,int64_t end) noexcept
    {
        if(end<=start || count<=0)return false;
        if(position>=end)return true; // legacy starts at the unnormalized cursor
        const auto plan=PlaylistLoopSegmentPlan::make(position,count,true,start,end,1);
        return plan.status()!=PlaylistLoopSegmentPlan::Status::Ready;
    }
    void skipLoopBoundary() noexcept
    {
        reset();
        if(gate_.load(std::memory_order_acquire)&1u)++loopBoundarySkipped_;
    }
    void end() noexcept { block_={}; }
    void reset() noexcept { end();coordinator_.reset(); }
    void compare(const TrackID& track,int64_t position,int count,
                 const juce::AudioBuffer<float>& legacy,bool complete) noexcept
    {
        if(track!=track_ || !block_.to ||
           gate_.load(std::memory_order_acquire)!=observedGate_)return;
        if(!complete || position!=position_ || count!=block_.count ||
           legacy.getNumChannels()!=2 || legacy.getNumSamples()<count)
        { ++rejected_;return; }
        shadow_.clear(0,count);
        if(!PlaylistIdentityTransitionRender::addTrackBlock(block_,track,position,
                                                             shadow_,old_,next_))
        { ++rejected_;return; }
        if(gate_.load(std::memory_order_acquire)!=observedGate_)return;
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
        if(gate_.load(std::memory_order_acquire)!=observedGate_)return;
        ++compared_;
        if(different)++mismatched_;
    }
    Counts counts() const noexcept
    { return {compared_.load(),transitions_.load(),rejected_.load(),mismatched_.load(),loopBoundarySkipped_.load()}; }
private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    TrackID track_;
    int capacity_;
    juce::AudioBuffer<float> shadow_,old_,next_;
    Exchange exchange_;
    Coordinator coordinator_;
    Coordinator::Block block_{};
    int64_t position_=0;
    // Existing isolated audit fixtures start enabled. Application owners
    // must suspend before initial capture and on every invalidation.
    std::atomic<uint32_t> gate_{1};
    uint32_t observedGate_=0; // callback thread only
    bool freshPublication_=false; // single control thread only
    std::atomic<uint32_t> compared_{0},transitions_{0},rejected_{0},mismatched_{0},loopBoundarySkipped_{0};
};
}
