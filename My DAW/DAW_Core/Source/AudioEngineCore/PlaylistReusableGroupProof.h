#pragma once
#include "PlaylistAtomicGroupHandoffProof.h"
#include <limits>

namespace DAW {

// QA lifecycle primitive. Single owner (begin/cancel/commit), one worker
// per slot. A worker must release its claim exactly once via finish(),
// never access the payload thereafter. Owner must join workers on teardown.
// Tagged state prevents an old queued request claiming a recycled slot.
template<class Core,std::size_t N>
class PlaylistReusableGroupProof {
    static_assert(N>0,"nonempty group");
    using U=std::uint64_t;
    static_assert(std::atomic<U>::is_always_lock_free,"lock-free tagged state required");
    enum Phase:U { Idle,Queued,Working,Ready,Abandoned };
    static constexpr U maxGeneration=std::numeric_limits<U>::max()>>3;
    static constexpr U tag(U gen,Phase p) noexcept {return (gen<<3)|p;}
    struct Slot {
        std::unique_ptr<Core> core;
        PlaylistGroupKeyForTests key{};
        std::atomic<U> state{0};
    };
    std::array<Slot,N> slots_{};
    U generation_=0; // owner-only
    bool spent_=true;
    void abandonQueued() noexcept {
        for(auto& s:slots_) {
            U expected=tag(generation_,Queued);
            s.state.compare_exchange_strong(expected,tag(generation_,Abandoned),
                std::memory_order_acq_rel,std::memory_order_acquire);
        }
    }
public:
    using Bank=std::array<std::unique_ptr<Core>,N>;
    using Keys=std::array<PlaylistGroupKeyForTests,N>;
    enum class Result { Accepted, Missing, Invalid, Spent };
    // Setup only, before any worker or generation.
    std::unique_ptr<Core>& setupCandidate(std::size_t i) noexcept {return slots_[i].core;}
    bool drained() const noexcept {
        if(!spent_)return false;
        for(const auto& s:slots_) {
            const auto v=s.state.load(std::memory_order_acquire);
            if(v!=tag(generation_,Ready)&&v!=tag(generation_,Abandoned)
                &&!(generation_==0&&v==tag(0,Idle)))return false;
        }
        return true;
    }
    bool begin(U gen) noexcept {
        if(gen<=generation_||gen>maxGeneration||!drained())return false;
        for(const auto& s:slots_)if(!s.core)return false;
        generation_=gen;spent_=false;
        for(auto& s:slots_)s.state.store(tag(gen,Queued),std::memory_order_release);
        return true;
    }
    Core* tryBegin(std::size_t i,U gen) noexcept {
        if(i>=N||!gen||gen>maxGeneration)return nullptr;
        auto& s=slots_[i];U expected=tag(gen,Queued);
        if(!s.state.compare_exchange_strong(expected,tag(gen,Working),
            std::memory_order_acq_rel,std::memory_order_acquire))return nullptr;
        return s.core.get();
    }
    // Only the worker which successfully claimed (i,gen) may call finish.
    // The owner never changes Working; even after cancellation it waits
    // for this terminal publication BEFORE recycling, not in the callback.
    void finish(std::size_t i,U gen,PlaylistGroupKeyForTests key,bool valid) noexcept {
        auto& s=slots_[i];
        s.key=key;
        s.state.store(tag(gen,valid?Ready:Abandoned),std::memory_order_release);
    }
    bool cancel() noexcept {
        if(spent_)return false;
        spent_=true;abandonQueued();return true;
    }
    // Research-only independent-lane recovery. Unlike tryCommit, this
    // explicitly permits a subset of disjoint DSP lanes to transfer.
    // Never use for dependent lanes or a transaction requiring all-or-none.
    // Ready is terminal for its worker; acquire covers state and PCM.
    // Snapshot each lane once, never touch a Working payload, and keep
    // late claims unavailable for reuse until their terminal publication.
    template<class Validator>
    Result tryCommitReadySubset(Bank& live,const Keys& current,
        std::array<bool,N>& transferred,Validator&& validate) noexcept {
        transferred.fill(false);
        if(spent_)return Result::Spent;
        spent_=true;
        abandonQueued();
        std::array<bool,N> ready{};
        bool any=false;
        for(std::size_t i=0;i<N;++i) {
            ready[i]=slots_[i].state.load(std::memory_order_acquire)==tag(generation_,Ready);
            any=any||ready[i];
        }
        // Validate the complete request identity before changing any owner
        // pointers, then validate only acquired candidate payloads.
        for(std::size_t i=0;i<N;++i) {
            if(current[i].generation!=generation_||!current[i].clip||!live[i]
                ||current[i].epoch!=current[0].epoch||current[i].position!=current[0].position)
                return Result::Invalid;
            for(std::size_t j=0;j<i;++j)
                if(current[j].clip==current[i].clip)return Result::Invalid;
            if(ready[i]) {
                const auto& s=slots_[i];
                if(!s.core||!(s.key==current[i])||!validate(i,*s.core))return Result::Invalid;
            }
        }
        if(!any)return Result::Missing;
        for(std::size_t i=0;i<N;++i)
            if(ready[i])live[i].swap(slots_[i].core);
        transferred=ready;
        return Result::Accepted;
    }
    template<class Validator>
    Result tryCommit(Bank& live,const Keys& current,Validator&& validate) noexcept {
        if(spent_)return Result::Spent;
        spent_=true;
        for(const auto& s:slots_)
            if(s.state.load(std::memory_order_acquire)!=tag(generation_,Ready)) {
                abandonQueued();return Result::Missing;
            }
        for(std::size_t i=0;i<N;++i) {
            const auto& s=slots_[i];
            if(current[i].generation!=generation_||!current[i].clip||!live[i]||!s.core
                ||!(s.key==current[i])||current[i].epoch!=current[0].epoch
                ||current[i].position!=current[0].position||!validate(i,*s.core))
                return Result::Invalid;
            for(std::size_t j=0;j<i;++j)
                if(current[j].clip==current[i].clip)return Result::Invalid;
        }
        for(std::size_t i=0;i<N;++i)live[i].swap(slots_[i].core);
        return Result::Accepted;
    }
};

} // namespace DAW
