#pragma once
#include <atomic>
#include <cstdint>

namespace playlist_recovery_prototype
{
// Experimental standalone admission model. Not wired into AudioEngine.
// Single producer, single consumer; payload remains immutable while ready.
// Producer may recycle only after consumer explicitly releases its lease.
struct Identity
{
    std::uint64_t clip, position, revision, epoch, parameters, generation;
    bool operator==(const Identity& b) const noexcept
    {
        return clip==b.clip && position==b.position && revision==b.revision
            && epoch==b.epoch && parameters==b.parameters && generation==b.generation;
    }
};

class Admission
{
    enum State : unsigned { empty, writing, ready, leased };
    static_assert(std::atomic<unsigned>::is_always_lock_free, "Lock-free state required");
    std::atomic<unsigned> state{empty};
    Identity identity{};
public:
    bool begin() noexcept
    {
        unsigned expected=empty;
        return state.compare_exchange_strong(expected,writing,std::memory_order_acquire);
    }
    // Producer only, after successful begin and completed payload preparation.
    void publish(const Identity& id) noexcept
    {
        identity=id;
        state.store(ready,std::memory_order_release);
    }
    // Consumer only. A stale candidate is discarded, never replayed.
    bool acquire(const Identity& expectedIdentity) noexcept
    {
        unsigned expected=ready;
        if(!state.compare_exchange_strong(expected,leased,std::memory_order_acquire))
            return false;
        if(!(identity==expectedIdentity))
        {
            release();
            return false;
        }
        return true;
    }
    // Consumer only, after successful acquire and completion of payload use.
    void release() noexcept { state.store(empty,std::memory_order_release); }
};
}
