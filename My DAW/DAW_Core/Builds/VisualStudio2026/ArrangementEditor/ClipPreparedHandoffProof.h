#pragma once
#include <array>
#include <atomic>
#include <cstdint>

namespace ArrangementEditor {

// Experimental ownership primitive. Fixed slots, one producer and one
// consumer; initialise payloads before starting either thread. A slot's
// payload and key are accessible only while its caller owns the slot.
// No graph integration or lifetime management is implied by this proof.
struct ClipPreparedHandoffKey {
    std::uint64_t generation=0, sourceRevision=0, parameterRevision=0;
    std::int64_t position=0;
    bool operator==(const ClipPreparedHandoffKey& b) const noexcept {
        return generation==b.generation && sourceRevision==b.sourceRevision
            && parameterRevision==b.parameterRevision && position==b.position;
    }
};

template<class Payload>
class ClipPreparedHandoffProof {
    enum State : unsigned { Free, Writing, Ready, Reading };
    static_assert(std::atomic<unsigned>::is_always_lock_free,
                  "Handoff state must use lock-free atomics");
    struct Slot {
        std::atomic<unsigned> state{Free};
        ClipPreparedHandoffKey key{};
        Payload payload{};
    };
    std::array<Slot,2> slots_{};
public:
    enum class Result { Unavailable, Stale, Acquired };
    // Setup only, before concurrent access.
    Payload& setupPayload(unsigned i) noexcept { return slots_[i].payload; }

    // Producer only. No retries inside the primitive.
    Payload* tryBegin(unsigned i) noexcept {
        if(i>=slots_.size())return nullptr;
        auto& s=slots_[i];
        unsigned expected=Free;
        if(!s.state.compare_exchange_strong(expected,Writing,
                std::memory_order_acquire,std::memory_order_relaxed))return nullptr;
        return &s.payload;
    }
    // Producer must own Writing; publish only after all payload writes.
    void publish(unsigned i,const ClipPreparedHandoffKey& key) noexcept {
        auto& s=slots_[i];
        s.key=key;
        s.state.store(Ready,std::memory_order_release);
    }
    // Producer owns Writing; abandon incomplete preparation.
    void cancel(unsigned i) noexcept {
        slots_[i].state.store(Free,std::memory_order_release);
    }

    // Consumer only, at the intended boundary. A mismatched publication
    // is discarded, so do not probe a slot intended for a future boundary.
    Result tryAcquire(unsigned i,const ClipPreparedHandoffKey& key,Payload*& out) noexcept {
        out=nullptr;
        if(i>=slots_.size())return Result::Unavailable;
        auto& s=slots_[i];
        unsigned expected=Ready;
        if(!s.state.compare_exchange_strong(expected,Reading,
                std::memory_order_acquire,std::memory_order_relaxed))return Result::Unavailable;
        if(!(s.key==key)) {
            s.state.store(Free,std::memory_order_release);
            return Result::Stale;
        }
        out=&s.payload;
        return Result::Acquired;
    }
    // Consumer must own Reading; call only after the final DSP access.
    void release(unsigned i) noexcept {
        slots_[i].state.store(Free,std::memory_order_release);
    }
};

} // namespace ArrangementEditor
