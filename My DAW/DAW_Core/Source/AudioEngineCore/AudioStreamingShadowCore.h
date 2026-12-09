#pragma once
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "AudioStreamingPrefetchCore.h"
#include "AudioStreamingActivationGate.h"
#include <cstring>

namespace DAW {
// Research-only raw PCM comparator. Install/remove and read diagnostics
// while all engine render owners are quiescent. Caller retains the immutable
// decoded source and guarantees that the worker reads the same immutable WAV.
// No disk access, allocation or waiting. Output substitution is explicit,
// quiescent opt-in only, and requires bitwise equality for every selected block.
class AudioStreamingShadowCore final
{
public:
    struct Counters
    {
        std::uint64_t observed=0,matched=0,mismatches=0,missing=0,failed=0,padded=0,switched=0;
    };
    AudioStreamingShadowCore(const ClipID& clip,const juce::AudioBuffer<float>& reference,
                             AudioStreamingPrefetchCore& prefetch)
        : clip_(clip),reference_(&reference),prefetch_(prefetch) {}
    bool accepts(const ClipID& clip,const juce::AudioBuffer<float>* reference) const noexcept
    {return reference==reference_&&clip==clip_;}
    const ClipID& clipId() const noexcept{return clip_;}
    const AudioStreamingPrefetchCore* controllerIdentity() const noexcept{return &prefetch_;}
    using Gate=AudioStreamingActivationGate;
    Gate::Decision armOutputQuiescent(const Gate::Conditions& c,const Gate::Evidence& e) noexcept
    {identity_=c.identity;return gate_.armQuiescent(c,e);}
    void disarmOutputQuiescent() noexcept{gate_.disarmQuiescent();}
    void observe(const ClipID& clip,const juce::AudioBuffer<float>* reference,
                 std::int64_t start,int count) noexcept
    { (void)select(clip,reference,start,count,0.0,nullptr,nullptr); }
    // Destination planes are caller-owned, distinct, capacity >= count.
    // No scratch pointers escape the single-owner guard.
    bool select(const ClipID& clip,const juce::AudioBuffer<float>* reference,
                 std::int64_t start,int count,double engineRate,float* outL,float* outR) noexcept
    {
        if(reference!=reference_||clip!=clip_||start<0||count<=0||
           count>AudioStreamingPrefetchCore::maxCallback||
           start>reference_->getNumSamples()||count>reference_->getNumSamples()-start||
           (reference_->getNumChannels()!=1&&reference_->getNumChannels()!=2))return false;
        // Avoid simultaneous mutation of the single-owner research controller.
        if(busy_.test_and_set(std::memory_order_acquire))return false;
        struct Guard{std::atomic_flag& f;~Guard(){f.clear(std::memory_order_release);}} guard{busy_};
        const auto result=prefetch_.render(start,count,l_.data(),r_.data(),count);
        if(!result.valid)
        {
            if(gate_.active())(void)gate_.selectBlock({});
            return false;
        }
        counters_.observed+=count;
        counters_.missing+=result.missing;
        counters_.failed+=result.failed;
        counters_.padded+=result.padded;
        // Do not classify an incomplete block as equivalent, even if the
        // reference happens to contain silence in the missing region.
        if(result.missing||result.failed||result.padded)
        {
            if(gate_.active())(void)gate_.selectBlock({});
            return false;
        }
        const auto* a=reference_->getReadPointer(0,static_cast<int>(start));
        const auto* b=reference_->getReadPointer(reference_->getNumChannels()-1,static_cast<int>(start));
        bool exact=true;
        for(int i=0;i<count;++i)
        {
            if(std::memcmp(a+i,l_.data()+i,sizeof(float))==0&&
               std::memcmp(b+i,r_.data()+i,sizeof(float))==0)
                ++counters_.matched;
            else {++counters_.mismatches;exact=false;}
        }
        if(!gate_.active())return false;
        Gate::Block block;
        block.identity=identity_;block.residentBlockReady=true;
        block.streamBlockComplete=exact;block.streamEligible=engineRate==double(identity_.rate)&&outL&&outR&&outL!=outR;
        block.workerHealthy=true; // complete exact block; external health/deadline evidence not wired yet
        block.frames=unsigned(count);
        if(gate_.selectBlock(block).route!=Gate::Route::stream)return false;
        std::copy_n(l_.data(),count,outL);std::copy_n(r_.data(),count,outR);
        counters_.switched+=count;return true;
    }
    Counters countersQuiescent() const noexcept{return counters_;}
private:
    ClipID clip_;
    const juce::AudioBuffer<float>* reference_;
    AudioStreamingPrefetchCore& prefetch_;
    std::atomic_flag busy_=ATOMIC_FLAG_INIT;
    std::array<float,AudioStreamingPrefetchCore::maxCallback> l_{},r_{};
    Counters counters_{};
    Gate gate_;
    Gate::Identity identity_{};
};

// Quiescent-only registry. Each admitted clip owns a distinct controller;
// sharing a source buffer is allowed, sharing its mutable playhead is not.
// Caller owns worker/controller/reference lifetimes through detachment.
class AudioStreamingShadowRegistryCore final
{
public:
    static constexpr unsigned maxSources=8;
    static constexpr std::size_t pcmBytesPerSource=
        (AudioStreamingCacheCore::slotCount*AudioStreamingCacheCore::maxFrames+
         AudioStreamingPrefetchCore::pageCount*AudioStreamingPrefetchCore::pageFrames+
         AudioStreamingCacheCore::maxFrames+
         AudioStreamingPrefetchCore::maxCallback)*2*sizeof(float);
    explicit AudioStreamingShadowRegistryCore(std::size_t pcmBudgetBytes=
        maxSources*pcmBytesPerSource) noexcept:budget_(pcmBudgetBytes){}
    bool admitQuiescent(AudioStreamingShadowCore& shadow) noexcept
    {
        if(size_>=maxSources||size_>=budget_/pcmBytesPerSource)return false;
        for(unsigned i=0;i<size_;++i)
            if(entries_[i]==&shadow||entries_[i]->clipId()==shadow.clipId()||
               entries_[i]->controllerIdentity()==shadow.controllerIdentity())return false;
        entries_[size_++]=&shadow;return true;
    }
    void clearQuiescent() noexcept{entries_.fill(nullptr);size_=0;}
    unsigned sizeQuiescent()const noexcept{return size_;}
    std::size_t reservedPcmBytesQuiescent()const noexcept{return size_*pcmBytesPerSource;}
    void observe(const ClipID& clip,const juce::AudioBuffer<float>* reference,
                 std::int64_t start,int count) noexcept
    { (void)select(clip,reference,start,count,0.0,nullptr,nullptr); }
    bool select(const ClipID& clip,const juce::AudioBuffer<float>* reference,
                std::int64_t start,int count,double rate,float* l,float* r) noexcept
    {
        for(unsigned i=0;i<size_;++i)
            if(entries_[i]->accepts(clip,reference))
                return entries_[i]->select(clip,reference,start,count,rate,l,r);
        return false;
    }
private:
    std::array<AudioStreamingShadowCore*,maxSources> entries_{};
    std::size_t budget_;
    unsigned size_=0;
};
}
