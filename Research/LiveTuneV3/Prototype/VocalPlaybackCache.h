#pragma once
#include "PitchShifter.h"
#include <atomic>
#include <cstring>
#include <tuple>
#include <memory>
#include <new>

namespace apex::v3 {
// Exact replay of completed Live Tune work for short repeat passes. A fully
// serialized, per-insert ring, never shared with the editor or the host.
// The hot path has no locks, allocations, retries, workers, or borrowed PCM.
class VocalPlaybackCache {
    using Engine=VocalCorrectionPrototype;
    static constexpr unsigned fullFrames=327680, mobileFrames=147456, slots=4608;
    static constexpr int historySize=PitchShifter::capacity;
    static_assert(historySize>=4096 && mobileFrames>2*historySize && mobileFrames<fullFrames);
    struct State {
        double logRatio,desired,hz,coeff,phase,delay,other,period;
        int since,note,held,fadePos,fadeLength,unvoiced;
        bool returning,analyzed;
        auto fields() const noexcept {
            return std::tie(logRatio,desired,hz,coeff,phase,delay,other,period,since,note,
                            held,fadePos,fadeLength,unvoiced,returning,analyzed);
        }
        static State read(const Engine& e) noexcept {
            const auto& c=e.controller;const auto& s=e.shifter;
            return {c.logRatio,c.desired,c.fundamental,c.coeff,s.livePhase,s.delay,s.other,s.period,
                    c.since,c.note,c.held,s.fadePos,s.fadeLength,s.unvoiced,s.returning,c.analyzed};
        }
        void apply(Engine& e,const float* input,int n) const noexcept {
            auto& c=e.controller;auto& s=e.shifter;
            // Entries are admitted only when both history rings are full.
            const int a=std::min(n,c.length-c.write),b=std::min(n,historySize-s.write);
            std::copy_n(input,a,c.ring.data()+c.write);
            std::copy_n(input+a,n-a,c.ring.data());
            std::copy_n(input,b,s.history.data()+s.write);
            std::copy_n(input+b,n-b,s.history.data());
            c.write=(c.write+n)%c.length;s.write=(s.write+n)%historySize;
            std::tie(c.logRatio,c.desired,c.fundamental,c.coeff,s.livePhase,s.delay,s.other,s.period,
                     c.since,c.note,c.held,s.fadePos,s.fadeLength,s.unvoiced,s.returning,c.analyzed)=fields();
        }
    };
    struct Entry {
        std::uint64_t at;
        std::int64_t position;
        int n;
        Controls controls;
        State before,after;
    };
    // Storage is allocated and touched in prepareToPlay only.
    // Keep the same DSP history on every device. Only the
    // optional repeat window changes. Longer loops go through the exact DSP.
    const unsigned frames;
    const std::unique_ptr<float[]> pcm;
    float* const dry;
    float* const wet;
#if defined(APEX_LITE) && APEX_LITE
    // The host splits buffers into at most 256-frame pieces. At 256 frames,
    // 576 entries cover the full 147456-frame ring on a 4 GiB device.
    // Shorter-than-planned slices may evict an entry earlier, in which case
    // all work falls back to the exact engine. PCM and history are unchanged.
    const unsigned strideHint, slotCount;
    std::unique_ptr<Entry[]> index;
    static constexpr unsigned preparedStride(int block) noexcept {
        // Allow space for a regular trailing piece as well as full slices.
        if(block<64) return 0;
        if(block<=256 || block%256==0)return std::min(block,256);
        return 128;
    }
#else
    std::array<Entry,slots> index{};
#endif
    std::uint64_t cursor=0, verifiedNext=0;
    int consecutive=0, zeros=0;
    std::uint64_t lastEnd=0, repeatUntil=0;
    std::uint64_t hits=0;
    inline static std::atomic<unsigned> users{0};
    explicit VocalPlaybackCache(unsigned size, int block) noexcept
        : frames(size), pcm(new(std::nothrow) float[2*size]{}),
          dry(pcm.get()), wet(dry ? dry+size : nullptr)
#if defined(APEX_LITE) && APEX_LITE
          , strideHint(preparedStride(block)),
          slotCount(strideHint ? std::min(slots,(size+strideHint-1)/strideHint) : slots),
          index(new(std::nothrow) Entry[slotCount]{})
#endif
          { (void)block; }
    void endReplay() noexcept {consecutive=0;verifiedNext=lastEnd=repeatUntil=0;}
    static bool equivalent(const Controls& a,const Controls& b) noexcept {
        return a.a4==b.a4 && a.retuneMs==b.retuneMs && a.humanize==b.humanize &&
               a.root==b.root && a.mask==b.mask && a.flexTune==b.flexTune &&
               a.vocalRange==b.vocalRange && a.tracking==b.tracking;
    }
    bool historyMatches(const Engine& e,std::uint64_t at) const noexcept {
        // Compare the entire delay line, including any samples needed by
        // pitch detection. No hash collisions, stale project IDs or assumptions
        // about upstream automation. At most three contiguous comparisons.
        int k=e.shifter.write,i=int((at-historySize)%frames),remaining=historySize;
        while(remaining>0){
            const int n=std::min({historySize-k,int(frames)-i,remaining});
            if(std::memcmp(e.shifter.history.data()+k,dry+i,n*sizeof(float))!=0)return false;
            k=(k+n)%historySize;i=(i+n)%int(frames);remaining-=n;
        }
        return true;
    }
    void store(float* dst,unsigned pos,const float* src,int n) const noexcept {
        const int a=std::min(n,int(frames-pos));
        std::copy_n(src,a,dst+pos);std::copy_n(src+a,n-a,dst);
    }
    // Precondition: n positive-zero samples, validated Live750us engine.
    bool advanceRest(Engine& e,int n) noexcept {
        auto& c=e.controller;
        auto& s=e.shifter;
        // prepare() clears both histories. Before the first ring wrap,
        // zeros == filled proves every sample since prepare was +0.
        // Any real input or interrupted history forces normal processing
        // until the original full-history rest condition is met.
        const bool fresh=s.filled<historySize && zeros==s.filled &&
            c.count==std::min(c.length,s.filled) && (c.analyzed || c.count<c.length) &&
            c.logRatio==0 && !s.returning;
        const bool drained=zeros==historySize && c.analyzed && s.unvoiced>=int(s.sr*.012);
        if((fresh || drained) && c.held==0 && c.note==-1 && c.desired==0 &&
           c.fundamental==0 && s.delay==s.nominal && !s.fadeLength){
#if defined(APEX_VOCAL_REST_TEST)
            ++rests;
#endif
            if(c.logRatio!=0)
                for(int i=0;i<n;++i)c.logRatio+=c.coeff*(c.desired-c.logRatio);
            c.write=(c.write+n)%c.length;
            if(c.analyzed)c.since=(c.since+n)%c.hop;
            else if(c.count+n>=c.length){
                // The first empty window reports unvoiced exactly on
                // sample length. Only subsequent samples advance since.
                c.analyzed=true;
                c.since=(c.count+n-c.length)%c.hop;
            }
            if(fresh){
                c.count=std::min(c.length,c.count+n);
                s.filled=std::min(historySize,s.filled+n);
                zeros=s.filled;
            }
            s.write=(s.write+n)%historySize;
            s.unvoiced=std::min(int(s.sr),s.unvoiced+n);
            consecutive=0;verifiedNext=0;
            return true;
        }
        return false;
    }
public:
#if defined(APEX_LITE) && APEX_LITE
    static constexpr int dryHistoryLimit=historySize;
    // Coalesce empty native callbacks, including the engine clock. No gate:
    // a negative zero, tiny transient or unconsumed delay tail falls back to
    // the normal 256-frame path. On success all retained dry samples since
    // reset (or at least historySize of them) were already positive zero.
    bool trySilentBlock(Engine& e,const float* input,int n,bool onTimeline) noexcept {
        static constexpr std::array<float,2048> silence{};
        if(!input || n<=0 || n>int(silence.size()) || !e.ready || !e.shifter.live ||
           e.controller.acquisition!=AcquisitionProfile::ExperimentalRecent10ms ||
           (zeros<historySize && zeros!=e.shifter.filled) ||
           std::memcmp(input,silence.data(),sizeof(float)*n) || !advanceRest(e,n))return false;
        const int tail=n%256;
        if(!onTimeline || (tail!=0 && tail<32 && tail!=16))endReplay();
        return true;
    }
#endif
    static constexpr std::size_t maximumIndexBytes() noexcept {
#if defined(APEX_LITE) && APEX_LITE
        return sizeof(Entry)*slots;
#else
        return 0; // regular index is already counted by sizeof
#endif
    }
    ~VocalPlaybackCache(){users.fetch_sub(1,std::memory_order_relaxed);}
    VocalPlaybackCache(const VocalPlaybackCache&)=delete;
    VocalPlaybackCache& operator=(const VocalPlaybackCache&)=delete;
    static constexpr unsigned replayFrames(int androidMemoryMiB) noexcept {
        return androidMemoryMiB>0 && androidMemoryMiB<=4096 ? mobileFrames : fullFrames;
    }
    static std::unique_ptr<VocalPlaybackCache> create(int androidMemoryMiB=0, int block=0) noexcept {
        // Bound the combined insert footprint even on projects with hundreds of clips.
        if(users.fetch_add(1,std::memory_order_relaxed)<32){
            if(auto* p=new(std::nothrow) VocalPlaybackCache(replayFrames(androidMemoryMiB),block)){
                std::unique_ptr<VocalPlaybackCache> cache(p);
#if defined(APEX_LITE) && APEX_LITE
                if(!p->index)return {};
#endif
                if(!p->pcm)return {}; // destructor releases the reserved insert
                return cache;
            }
        }
        users.fetch_sub(1,std::memory_order_relaxed);
        return {};
    }
    void interrupt() noexcept {zeros=0;endReplay();}
    // No timeline is eligible for replay here. Retain ONLY the exact-zero
    // history across calls, so a stopped/armed track still renders tails and
    // every incoming sample, without re-analyzing long stretches of zeros.
    void renderWithoutReplay(Engine& e,float* x,int n) noexcept {
        endReplay();
        render(e,x,n,0,false,true);
    }
#if defined(APEX_VOCAL_REST_TEST)
    unsigned rests=0;
    std::size_t allocatedBytes() const noexcept {
        auto bytes=sizeof(*this)+sizeof(float)*2*frames;
#if defined(APEX_LITE) && APEX_LITE
        bytes+=sizeof(Entry)*slotCount;
#endif
        return bytes;
    }
    static bool sameState(const Engine& a,const Engine& b) noexcept {
        const auto& c=a.controller;
        const auto& d=b.controller;
        const auto& s=a.shifter;
        const auto& t=b.shifter;
        return State::read(a).fields()==State::read(b).fields() &&
               c.write==d.write && c.count==d.count && s.write==t.write && s.filled==t.filled &&
               !std::memcmp(c.ring.data(),d.ring.data(),sizeof(float)*c.ring.size()) &&
               !std::memcmp(s.history.data(),t.history.data(),sizeof(float)*s.history.size());
    }
#endif
    // Once per host block. A straight pass does not populate the PCM ring.
    // A manual short rewind arms it for the region being rehearsed. Long
    // loops do not fit, so they retain only the exact-rest optimization.
    bool repeating(std::int64_t position,int n,std::uint64_t loopFrames) noexcept {
        if(position<0 || n<=0){interrupt();return false;}
        const auto begin=std::uint64_t(position);
        const auto limit=std::uint64_t(frames-historySize);
        if(loopFrames)repeatUntil=0;
        else if(begin<lastEnd)repeatUntil=lastEnd-begin<=limit?lastEnd:0;
        lastEnd=begin+unsigned(n);
        return loopFrames?loopFrames<=limit:begin<repeatUntil;
    }
    std::uint64_t reusedBlocks() const noexcept{return hits;}
    // Native Live750us / ExperimentalRecent10ms insert only. Use a new cache
    // on reprepare. The caller has already sanitized the in-place mono input.
    void render(Engine& e,float* x,int n,std::int64_t position,bool keep=true,
                bool allow16=false) noexcept {
        // Some hosts request 16-frame slices of a larger callback. Keep the
        // same proven silence/loop checks and memory budget for those slices.
        const bool shortTail=n<32 && !(allow16 && n==16);
        if(position<0 || n<=0 || n>256 || !e.ready || !e.shifter.live ||
           e.controller.acquisition!=AcquisitionProfile::ExperimentalRecent10ms){
            interrupt();e.process(x,x,n);return;
        }
        // render() receives at most 256 frames from the native insert. An
        // odd final slice cannot be indexed for replay, but a run of exact
        // zeros is still continuous across that boundary.
        if(shortTail){endReplay();keep=false;}
        // Skip empty backing tracks only after the entire retained input
        // and both taps are silent. Keep the original analysis clock and
        // ratio smoothing even for long Retune settings. No gate threshold.
        static constexpr std::array<float,256> empty{};
        if(std::memcmp(x,empty.data(),sizeof(float)*n)==0){
            if(advanceRest(e,n))return;
            zeros=std::min(historySize,zeros+n);
        }else zeros=0;
        if(!keep){
            consecutive=0;verifiedNext=0;
            e.process(x,x,n);return;
        }
        const unsigned stride=n==16?16:(n<64?32:64);
#if defined(APEX_LITE) && APEX_LITE
        const auto step=strideHint?std::min(unsigned(n),strideHint):stride;
        auto& entry=index[(std::uint64_t(position)/step)%slotCount];
#else
        auto& entry=index[(std::uint64_t(position)/stride)%slots];
#endif
        const auto& controls=e.controller.controls;
        const State before=State::read(e);
        const auto pos=unsigned(cursor%frames);
        const auto old=unsigned(entry.at%frames);
        const bool eligible=consecutive==historySize && e.shifter.filled==historySize &&
                            e.controller.count==e.controller.length;
        // Require that the original input, output and complete preceding history
        // still reside in the ring. Read before writing, even for overlapped turns.
        const int a=std::min(n,int(frames-old));
        const bool use=eligible && entry.n==n && entry.position==position &&
            entry.at>=historySize && cursor-entry.at<=frames-historySize &&
            equivalent(controls,entry.controls) && before.fields()==entry.before.fields() &&
            std::memcmp(x,dry+old,a*sizeof(float))==0 &&
            std::memcmp(x+a,dry,(n-a)*sizeof(float))==0 &&
            (entry.at==verifiedNext || historyMatches(e,entry.at));
        // A contiguous hit proves the next history by induction, since
        // both engines consumed exactly the same samples. Any discontinuity
        // requires another full history comparison.
        verifiedNext=use?entry.at+unsigned(n):0;
        store(dry,pos,x,n);
        if(use){
            entry.after.apply(e,x,n);
            std::copy_n(wet+old,a,x);std::copy_n(wet,n-a,x+a);++hits;
        }else e.process(x,x,n);
        store(wet,pos,x,n);
        // Don't destroy a good entry during the short reacquisition window.
        if(eligible)entry={cursor,position,n,controls,before,State::read(e)};
        consecutive=std::min(historySize,consecutive+n);cursor+=unsigned(n);
    }
};
static_assert(sizeof(VocalPlaybackCache)+VocalPlaybackCache::maximumIndexBytes()+2*sizeof(float)*VocalPlaybackCache::replayFrames(0)<4*1024*1024,"per-insert cache budget");
}
