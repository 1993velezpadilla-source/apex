#pragma once
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "AudioStreamingWindowedHermiteCore.h"
#include "AudioStreamingActivationGate.h"
#include "AudioStreamingLiveTelemetryCore.h"
#include "AudioStreamingRuntimeProtectionCore.h"
#include <atomic>

namespace DAW {
// Experimental mixer bridge. The resident reference remains alive; every
// candidate is checked before the mixer can use it. No disk, wait or allocation
// in select(). Caller owns source/controller lifetime and quiescent publication.
class AudioStreamingHermiteMixerBridge final
{
public:
    using H=AudioStreamingWindowedHermiteCore;
    using Gate=AudioStreamingActivationGate;
    struct Counters {std::uint64_t selected=0,unavailable=0,mismatch=0,rejected=0,protectedFallback=0;};
    // Explicit synthetic clock hook for deterministic research fixtures.
    // Null reader uses the actual high-resolution device-host clock.
    using TickReader=juce::int64(*)(void*) noexcept;
    AudioStreamingHermiteMixerBridge(const ClipID& clip,const juce::AudioBuffer<float>& reference,
                                    H::Source& source,TickReader clock=nullptr,void* context=nullptr)
        :clip_(clip),reference_(&reference),source_(source),clock_(clock),clockContext_(context){}
    Gate::Decision armQuiescent(const Gate::Conditions& c,const Gate::Evidence& e)noexcept
    {
        identity_=c.identity;
        const auto d=gate_.armQuiescent(c,e);
        ticksPerSecond_=juce::Time::getHighResolutionTicksPerSecond();
        if(d.route==Gate::Route::stream)protection_.armQuiescent();
        else protection_.disarmQuiescent();
        return d;
    }
    void disarmQuiescent()noexcept{gate_.disarmQuiescent();protection_.disarmQuiescent();}
    Counters countersQuiescent()const noexcept{return counters_;}
    bool select(const ClipID& clip,const juce::AudioBuffer<float>* reference,
                H::Position begin,H::Position end,bool reversed,double delta,
                const double* rates,int n,double engineRate,float* l,float* r,AudioStreamingLiveTelemetryCore::Event* observation=nullptr)noexcept
    {
        using T=AudioStreamingLiveTelemetryCore;
        T::Event local;
        auto& event=observation?*observation:local;
        event={};
        if(clip!=clip_||reference!=reference_)return false;
        if(busy_.test_and_set(std::memory_order_acquire)){event.outcome=T::Outcome::busy;return false;}
        struct Guard{std::atomic_flag& flag;~Guard(){flag.clear(std::memory_order_release);}} guard{busy_};
        if(!gate_.active()){event.outcome=T::Outcome::disabled;return false;}
        if(!l||!r||l==r||!rates||n<=0||n>H::maxFrames||
           unsigned(n)>identity_.buffer||engineRate!=double(identity_.rate)||
           (reference_->getNumChannels()!=1&&reference_->getNumChannels()!=2))
        {++counters_.rejected;event.outcome=T::Outcome::rejected;return fault();}
        const auto started=readTicks();
        const auto d=hermite_.render(source_,reference_->getNumSamples(),begin,end,reversed,
            delta,rates,n,candidateL_.data(),candidateR_.data(),H::maxFrames);
        event.missing=d.missing;event.failed=d.failed;event.padded=d.padded;
        event.recoveryChunks=d.recoveryChunks;event.integrityFault=source_.integrityFault();
        if(d.status==H::Status::invalid)
        {++counters_.rejected;event.outcome=T::Outcome::rejected;return fault();}
        if(d.status!=H::Status::complete||event.integrityFault)
        {++counters_.unavailable;event.outcome=T::Outcome::unavailable;return fault();}
        // Preserve precisely the native resident polynomial including rounding.
        for(int ch=0;ch<2;++ch)
        {
            auto* src=reference_->getReadPointer(ch?reference_->getNumChannels()-1:0);
            const auto& candidate=ch?candidateR_:candidateL_;
            double offset=delta;
            const auto safe=[&](H::Position i)noexcept{return i>=begin&&i<end?src[i]:0.f;};
            for(int s=0;s<n;++s)
            {
                const double pos=reversed?double(end-1)-offset:double(begin)+offset;
                const auto i=H::Position(std::floor(pos));
                const float frac=float(pos-double(i));
                const float y0=safe(i-1),y1=safe(i),y2=safe(i+1),y3=safe(i+2);
                const float c0=y1,c1=0.5f*(y2-y0);
                const float c2=y0-2.5f*y1+2.0f*y2-0.5f*y3;
                const float c3=0.5f*(y3-y0)+1.5f*(y1-y2);
                const float expected=((c3*frac+c2)*frac+c1)*frac+c0;
                if(std::memcmp(&expected,&candidate[s],sizeof(float))!=0)
                {++counters_.mismatch;event.outcome=T::Outcome::mismatch;return fault();}
                offset+=rates[s];
            }
        }
        // Measure candidate rendering AND resident verification before
        // publication. Use actual clip block length, not prepared capacity.
        // The conservative budget leaves room for the rest of the mixer.
        const auto finished=readTicks();
        const auto budget=ticksPerSecond_>0&&identity_.rate>0
            ? static_cast<std::uint64_t>(double(n)*double(ticksPerSecond_)/double(identity_.rate)):0;
        using P=AudioStreamingRuntimeProtectionCore;
        const auto decision=protection_.observe(
            finished>=started?static_cast<std::uint64_t>(finished-started):0,
            finished>=started?budget:0,
            d.recoveryChunks>0||d.missing>0||d.failed>0||d.padded>0);
        if(decision!=P::Decision::allow)
        {
            ++counters_.protectedFallback;
            event.outcome=T::Outcome::protectedFallback;
            return fault();
        }
        Gate::Block b;b.identity=identity_;b.residentBlockReady=true;
        b.streamBlockComplete=true;b.streamEligible=true;b.workerHealthy=true;
        b.frames=unsigned(n);
        if(gate_.selectBlock(b).route!=Gate::Route::stream){event.outcome=T::Outcome::rejected;return false;}
        std::copy_n(candidateL_.data(),n,l);std::copy_n(candidateR_.data(),n,r);
        counters_.selected+=n;event.outcome=T::Outcome::selected;event.frames=unsigned(n);return true;
    }
private:
    juce::int64 readTicks()const noexcept{return clock_?clock_(clockContext_):juce::Time::getHighResolutionTicks();}
    bool fault()noexcept{(void)gate_.selectBlock({});return false;}
    ClipID clip_;
    const juce::AudioBuffer<float>* reference_;
    H::Source& source_;
    const TickReader clock_;
    void* const clockContext_;
    H hermite_;
    Gate gate_;
    AudioStreamingRuntimeProtectionCore protection_;
    juce::int64 ticksPerSecond_=0;
    Gate::Identity identity_{};
    std::atomic_flag busy_=ATOMIC_FLAG_INIT;
    std::array<float,H::maxFrames> candidateL_{},candidateR_{};
    Counters counters_{};
};
}
