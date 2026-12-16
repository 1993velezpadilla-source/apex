#pragma once
#include "../Prototype/CorrectionController.h"
#include <array>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <optional>

namespace apex::v3::native {
// Values in parameter units. Only these three parameters belong to a style.
struct VocalStyle {
    const char* name;
    float retuneMs, humanize, flex;
};
inline constexpr std::array<VocalStyle,3> vocalStyles{{
    {"Soft",55.f,.60f,.40f}, {"Medium",16.f,.25f,.10f}, {"Hard",2.f,0.f,0.f}
}};

// Single audio writer, single editor reader. No reference to an editor is
// retained by the processor. Cancelling or restarting never waits for audio.
class RangeCapture {
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    static constexpr unsigned capacity=16384;
    std::array<float,capacity> ring;
    std::atomic<unsigned> requested{0}, acknowledged{0}, published{0}, consumed{0}, failed{0};
    unsigned serial=0; // editor only
    unsigned epoch=0, written=0; // audio only
    unsigned rate=0; // immutable between acknowledgement and next request
    friend class RangeAnalysis;
public:
    // Editor thread. Ignore any in-flight write until the new epoch is acknowledged.
    void start() noexcept {
        if(++serial==0)++serial;
        consumed.store(0,std::memory_order_relaxed);
        requested.store(serial,std::memory_order_release);
    }
    void stop() noexcept {requested.store(0,std::memory_order_release);}
    // Audio thread. Do not concatenate audio across bypass or device resets.
    void interrupt() noexcept {
        if(epoch!=0 && written<5*rate && requested.load(std::memory_order_acquire)==epoch)
            failed.store(epoch,std::memory_order_release);
    }
    void push(const float* dry,int n,double sampleRate) noexcept {
        const unsigned token=requested.load(std::memory_order_acquire);
        if(!token || !dry || n<=0)return;
        if(!std::isfinite(sampleRate)||sampleRate<8000||sampleRate>96000){
            failed.store(token,std::memory_order_release);return;
        }
        const auto hz=unsigned(sampleRate+.5);
        if(token!=epoch){
            epoch=token; written=0; rate=hz;
            published.store(0,std::memory_order_relaxed);
            acknowledged.store(token,std::memory_order_release);
        }
        if(written>=5*rate||failed.load(std::memory_order_relaxed)==epoch)return;
        const unsigned count=std::min(unsigned(n),5*rate-written);
        const unsigned unread=written-consumed.load(std::memory_order_acquire);
        if(hz!=rate || unread>capacity || count>capacity-unread){
            failed.store(epoch,std::memory_order_release);return;
        }
        const auto index=written%capacity, first=std::min(count,capacity-index);
        std::copy_n(dry,first,ring.data()+index);
        std::copy_n(dry+first,count-first,ring.data());
        written+=count;
        published.store(written,std::memory_order_release);
    }
};

// Construct and use only on the editor thread. This detector always listens
// across the full range, even when the audible plugin has a narrower range.
class RangeAnalysis {
    CorrectionController detector;
    std::array<double,500> pitches{};
    unsigned rate=0, frames=0, hops=0, voiced=0;
    double tracking;
public:
    enum class Status { active, interrupted, complete };
    explicit RangeAnalysis(double threshold):tracking(threshold){}
    unsigned observations() const noexcept {return hops;}
    Status poll(RangeCapture& source) noexcept {
        const auto token=source.requested.load(std::memory_order_acquire);
        if(!token||source.failed.load(std::memory_order_acquire)==token)return Status::interrupted;
        if(source.acknowledged.load(std::memory_order_acquire)!=token)return Status::active;
        if(rate==0){
            rate=source.rate;
            Controls controls; controls.tracking=tracking;
            if(!detector.prepare(rate,AcquisitionProfile::ExperimentalRecent10ms) ||
               !detector.setControls(controls))return Status::interrupted;
        }
        const unsigned end=source.published.load(std::memory_order_acquire);
        std::array<float,960> scratch;
        std::array<double,960> ratios;
        while(hops<pitches.size()){
            const auto next=(hops+1)*rate/100;
            if(next>end)break;
            const auto count=next-frames;
            for(unsigned i=0;i<count;++i)scratch[i]=source.ring[(frames+i)%RangeCapture::capacity];
            frames=next;
            source.consumed.store(frames,std::memory_order_release);
            detector.process(scratch.data(),ratios.data(),int(count));
            const double hz=detector.detectedHz();
            if(hz>=55 && hz<=1000)pitches[voiced++]=hz;
            ++hops;
        }
        return hops==pitches.size()?Status::complete:Status::active;
    }
    std::optional<VocalRange> suggestion() {
        if(hops!=pitches.size()||voiced<150)return {};
        std::sort(pitches.begin(),pitches.begin()+voiced);
        const double margin=std::exp2(3./12.);
        const auto low=pitches[voiced*5/100]/margin, high=pitches[voiced*95/100]*margin;
        for(auto candidate:{VocalRange::BaritoneBass,VocalRange::AltoTenor,VocalRange::Soprano}){
            const auto edge=rangeLimits(candidate);
            if(low>=edge.low&&high<=edge.high)return candidate;
        }
        return VocalRange::Full;
    }
};
}
