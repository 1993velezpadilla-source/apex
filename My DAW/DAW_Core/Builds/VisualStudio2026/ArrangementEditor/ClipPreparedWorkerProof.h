#pragma once
#include "ClipPreparedHandoffProof.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <type_traits>

namespace ArrangementEditor {

// QA-only SPSC command queue. One submitter, one background consumer.
// All times are monotonic ticks in the same clock domain. No borrowed
// pointers or mutable DSP state in a request. Lifetime of source snapshots
// and dispatch of real graph work remain external responsibilities.
struct ClipPreparedWorkRequest {
    ClipPreparedHandoffKey key{};
    std::uint64_t deadline=0, estimatedCost=0;
    unsigned slot=0;
};

template<unsigned Capacity=16>
class ClipPreparedWorkerProof {
    static_assert(Capacity>=2,"One ring cell is reserved");
    static_assert(std::atomic<unsigned>::is_always_lock_free,"Lock-free indices required");
    static_assert(std::is_trivially_copyable<ClipPreparedWorkRequest>::value,"Value requests only");
    std::array<ClipPreparedWorkRequest,Capacity> requests_{};
    alignas(64) std::atomic<unsigned> write_{0};
    alignas(64) std::atomic<unsigned> read_{0};
public:
    enum class Admission { Accepted, Stale, Expired, InsufficientSlack, Invalid };
    bool trySubmit(const ClipPreparedWorkRequest& request) noexcept {
        const unsigned w=write_.load(std::memory_order_relaxed);
        const unsigned next=(w+1)%Capacity;
        if(next==read_.load(std::memory_order_acquire))return false;
        requests_[w]=request;
        write_.store(next,std::memory_order_release);
        return true;
    }
    bool tryTake(ClipPreparedWorkRequest& request) noexcept {
        const unsigned r=read_.load(std::memory_order_relaxed);
        if(r==write_.load(std::memory_order_acquire))return false;
        request=requests_[r];
        read_.store((r+1)%Capacity,std::memory_order_release);
        return true;
    }
    // Conservative non-preemptive admission: the estimated job plus reserve
    // must fit before the deadline. Subtraction avoids unsigned overflow.
    static Admission admit(const ClipPreparedWorkRequest& request,
                           const ClipPreparedHandoffKey& current,
                           std::uint64_t now,std::uint64_t reserve) noexcept {
        if(request.slot>=2||request.estimatedCost==0)return Admission::Invalid;
        if(!(request.key==current))return Admission::Stale;
        if(now>=request.deadline)return Admission::Expired;
        const auto slack=request.deadline-now;
        if(reserve>slack||request.estimatedCost>slack-reserve)
            return Admission::InsufficientSlack;
        return Admission::Accepted;
    }
    static bool canPublish(const ClipPreparedWorkRequest& request,
                           const ClipPreparedHandoffKey& current,
                           std::uint64_t now) noexcept {
        return request.key==current && now<request.deadline;
    }
};

} // namespace ArrangementEditor
