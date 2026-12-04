#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <cstddef>

namespace DAW {

// QA-only single-generation, single-consumer ownership transaction.
// Each worker owns its distinct candidate until release publication.
// The owner must drain workers before destroying this object. No reset
// or reuse; the next generation requires a separate prepared transaction.
struct PlaylistGroupKeyForTests {
    std::uint64_t generation=0, clip=0, sourceRevision=0, parameterRevision=0, epoch=0;
    std::int64_t position=0;
    bool operator==(const PlaylistGroupKeyForTests& b) const noexcept {
        return generation==b.generation && clip==b.clip && sourceRevision==b.sourceRevision
            && parameterRevision==b.parameterRevision && epoch==b.epoch && position==b.position;
    }
};
template<class Core,std::size_t N>
class PlaylistAtomicGroupHandoffProof {
    static_assert(N>0,"nonempty group required");
    static_assert(std::atomic<bool>::is_always_lock_free,"lock-free publication required");
    struct Slot {
        std::unique_ptr<Core> core;
        PlaylistGroupKeyForTests key{};
        std::atomic<bool> ready{false};
    };
    std::array<Slot,N> slots_{};
    bool spent_=false; // owner only
public:
    using Bank=std::array<std::unique_ptr<Core>,N>;
    using Keys=std::array<PlaylistGroupKeyForTests,N>;
    enum class Result { Accepted, Missing, Invalid, Spent };
    // Setup only, prior to worker launch. A worker accesses only its own slot.
    std::unique_ptr<Core>& setupCandidate(std::size_t i) noexcept {return slots_[i].core;}
    Core& workerCandidate(std::size_t i) noexcept {return *slots_[i].core;}
    // Exactly once per slot, by its worker. No payload access after publish.
    void publish(std::size_t i,PlaylistGroupKeyForTests key) noexcept {
        slots_[i].key=key;
        slots_[i].ready.store(true,std::memory_order_release);
    }
    // Single render owner, no other bank observers during commit. First
    // acquire ALL publications, then validate ALL candidates, then swap.
    // No allocation, destruction, waiting or partial commit in this path.
    template<class Validator>
    Result tryCommit(Bank& live,const Keys& current,Validator&& validate) noexcept {
        if(spent_)return Result::Spent;
        spent_=true;
        for(const auto& s:slots_)
            if(!s.ready.load(std::memory_order_acquire))return Result::Missing;
        for(std::size_t i=0;i<N;++i) {
            const auto& s=slots_[i];
            if(!current[i].generation||!current[i].clip||!live[i]||!s.core
                ||!(s.key==current[i])||current[i].generation!=current[0].generation
                ||current[i].epoch!=current[0].epoch||current[i].position!=current[0].position
                ||!validate(i,*s.core))return Result::Invalid;
            for(std::size_t j=0;j<i;++j)
                if(current[j].clip==current[i].clip)return Result::Invalid;
        }
        for(std::size_t i=0;i<N;++i)live[i].swap(slots_[i].core);
        return Result::Accepted;
    }
};

} // namespace DAW
