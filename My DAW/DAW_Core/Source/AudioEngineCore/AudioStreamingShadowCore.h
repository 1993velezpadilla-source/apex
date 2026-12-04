#pragma once
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "AudioStreamingPrefetchCore.h"
#include <cstring>

namespace DAW {
// Research-only raw PCM comparator. Install/remove and read diagnostics
// while all engine render owners are quiescent. Caller retains the immutable
// decoded source and guarantees that the worker reads the same immutable WAV.
// No disk access, allocation or waiting in observe(). Never supplies audio.
class AudioStreamingShadowCore final
{
public:
    struct Counters
    {
        std::uint64_t observed=0,matched=0,mismatches=0,missing=0,failed=0,padded=0;
    };
    AudioStreamingShadowCore(const ClipID& clip,const juce::AudioBuffer<float>& reference,
                             AudioStreamingPrefetchCore& prefetch)
        : clip_(clip),reference_(&reference),prefetch_(prefetch) {}
    void observe(const ClipID& clip,const juce::AudioBuffer<float>* reference,
                 std::int64_t start,int count) noexcept
    {
        if(reference!=reference_||clip!=clip_||start<0||count<=0||
           count>AudioStreamingPrefetchCore::maxCallback||
           start>reference_->getNumSamples()||count>reference_->getNumSamples()-start||
           (reference_->getNumChannels()!=1&&reference_->getNumChannels()!=2))return;
        // Avoid simultaneous mutation of the single-owner research controller.
        if(busy_.test_and_set(std::memory_order_acquire))return;
        struct Guard{std::atomic_flag& f;~Guard(){f.clear(std::memory_order_release);}} guard{busy_};
        const auto result=prefetch_.render(start,count,l_.data(),r_.data(),count);
        if(!result.valid)return;
        counters_.observed+=count;
        counters_.missing+=result.missing;
        counters_.failed+=result.failed;
        counters_.padded+=result.padded;
        // Do not classify an incomplete block as equivalent, even if the
        // reference happens to contain silence in the missing region.
        if(result.missing||result.failed||result.padded)return;
        const auto* a=reference_->getReadPointer(0,static_cast<int>(start));
        const auto* b=reference_->getReadPointer(reference_->getNumChannels()-1,static_cast<int>(start));
        for(int i=0;i<count;++i)
        {
            if(std::memcmp(a+i,l_.data()+i,sizeof(float))==0&&
               std::memcmp(b+i,r_.data()+i,sizeof(float))==0)
                ++counters_.matched;
            else ++counters_.mismatches;
        }
    }
    Counters countersQuiescent() const noexcept{return counters_;}
private:
    ClipID clip_;
    const juce::AudioBuffer<float>* reference_;
    AudioStreamingPrefetchCore& prefetch_;
    std::atomic_flag busy_=ATOMIC_FLAG_INIT;
    std::array<float,AudioStreamingPrefetchCore::maxCallback> l_{},r_{};
    Counters counters_{};
};
}
