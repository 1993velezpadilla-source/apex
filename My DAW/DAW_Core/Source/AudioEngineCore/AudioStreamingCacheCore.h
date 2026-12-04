#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>

namespace DAW {
// Bounded SPSC PCM handoff. One audio owner submits AND consumes; one
// worker services requests in FIFO order. Construct/destroy off callback;
// stop and join worker before destruction. No disk or wait in owner methods.
class AudioStreamingCacheCore final
{
public:
    static constexpr int slotCount=4,maxFrames=16384;
    using Ticket=std::uint64_t;
    struct Key { std::uint64_t epoch=0; std::int64_t start=0; int count=0; };
    enum class Status { invalid, pending, complete, padded, failed, stale };
    struct Result { Status status=Status::invalid; int decodedFrames=0; };
    static constexpr std::size_t pcmFloats=slotCount*maxFrames*2u;
    AudioStreamingCacheCore():owned_(new float[pcmFloats]{}),pcm_(owned_.get()){bind();}
    // Storage lifetime and exclusivity guaranteed by the quiescent owner.
    AudioStreamingCacheCore(float* pcm,std::size_t count):pcm_(pcm)
    {
        if(!pcm||count<pcmFloats)throw std::invalid_argument("stream cache PCM");
        bind();
    }
    AudioStreamingCacheCore(const AudioStreamingCacheCore&)=delete;
    AudioStreamingCacheCore& operator=(const AudioStreamingCacheCore&)=delete;

    // Zero ticket = invalid/full. No overwrite or blocking on a full queue.
    Ticket submit(Key key) noexcept
    {
        if(!key.epoch||key.start<0||key.count<=0||key.count>maxFrames||
           issued_==std::numeric_limits<Ticket>::max())return 0;
        auto& slot=slots_[write_];
        if(slot.state.load(std::memory_order_acquire)!=free)return 0;
        slot.key=key;slot.ticket=++issued_;
        slot.state.store(queued,std::memory_order_release);
        write_=next(write_);
        return issued_;
    }

    // Worker only. Decoder returns [0,count] valid frames or -1 on failure.
    // No publication of partial failures; suffix is explicitly zeroed.
    template<class Decode>
    bool serviceOne(Decode&& decode) noexcept
    {
        auto& slot=slots_[work_];
        if(slot.state.load(std::memory_order_acquire)!=queued)return false;
        int n=-1;
        try { n=decode(slot.key,slot.left,slot.right); }
        catch(...) { n=-1; }
        if(n<0||n>slot.key.count)n=-1;
        const int begin=n<0?0:n;
        std::fill_n(slot.left+begin,slot.key.count-begin,0.f);
        std::fill_n(slot.right+begin,slot.key.count-begin,0.f);
        slot.decoded=n;
        slot.state.store(ready,std::memory_order_release);
        work_=next(work_);
        return true;
    }

    // Owner only. Pending/invalid/stale leave output untouched. A failed
    // decode returns zeros and releases the slot. Epoch mismatch discards
    // old PCM; caller must retry pending stale head until worker completes.
    // Output pointers must be disjoint and have at least capacity floats.
    Result consume(Ticket ticket,std::uint64_t epoch,float* left,float* right,int capacity) noexcept
    {
        if(!ticket||!epoch)return {};
        auto& slot=slots_[read_];
        const auto state=slot.state.load(std::memory_order_acquire);
        if(state==free||slot.ticket!=ticket)return {};
        if(state!=ready)return {Status::pending,0};
        if(slot.key.epoch!=epoch)
        {
            release(slot);
            return {Status::stale,0};
        }
        if(!left||!right||left==right||capacity<slot.key.count)return {};
        std::copy_n(slot.left,slot.key.count,left);
        std::copy_n(slot.right,slot.key.count,right);
        const int n=slot.decoded;
        const auto status=n<0?Status::failed:n==slot.key.count?Status::complete:Status::padded;
        release(slot);
        return {status,n<0?0:n};
    }

private:
    enum State:unsigned {free,queued,ready};
    static_assert(std::atomic<unsigned>::is_always_lock_free,"lock-free slot state required");
    struct alignas(64) Slot
    {
        std::atomic<unsigned> state{free};
        Key key{};
        Ticket ticket=0;
        int decoded=0;
        float* left=nullptr;float* right=nullptr;
    };
    static constexpr unsigned next(unsigned i)noexcept{return (i+1u)%slotCount;}
    void release(Slot& slot)noexcept
    {
        slot.state.store(free,std::memory_order_release);
        read_=next(read_);
    }
    void bind() noexcept
    {
        for(std::size_t i=0;i<slotCount;++i)
        {
            slots_[i].left=pcm_+i*2u*maxFrames;
            slots_[i].right=slots_[i].left+maxFrames;
        }
    }
    std::unique_ptr<float[]> owned_;
    float* pcm_;
    std::array<Slot,slotCount> slots_{};
    alignas(64) unsigned write_=0,read_=0;
    Ticket issued_=0;
    alignas(64) unsigned work_=0;
};
}
