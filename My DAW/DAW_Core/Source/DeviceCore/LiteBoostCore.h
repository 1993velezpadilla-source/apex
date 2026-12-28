#pragma once
#include <array>
#include <atomic>
#include <cstdint>

namespace DAW::lite
{
// Called with the same stack-local counter for all slices of one native
// delivery. A missing or rejected slice must never become a deadline.
inline bool finishDelivery (int* remaining, int slice, int total) noexcept
{
    if (!remaining || *remaining <= 0) return false;
    if (slice <= 0 || slice > *remaining || *remaining > total)
    {
        *remaining = -1;
        return false;
    }
    *remaining -= slice;
    return *remaining == 0;
}

// The message thread permits one observation at a time. A stalled UI
// cannot build up a backlog of dozens of driver calls.
class SampleGate
{
public:
    void arm() noexcept { ready.store (true, std::memory_order_release); }
    void stop() noexcept { ready.store (false, std::memory_order_release); }
    bool take() noexcept
    {
        return ready.load (std::memory_order_acquire)
            && ready.exchange (false, std::memory_order_acq_rel);
    }
private:
    static_assert (std::atomic<bool>::is_always_lock_free);
    std::atomic<bool> ready {false};
};

// Single admitted device callback and a single message-thread consumer.
// Dropping telemetry never changes the audio delivered or stalls a callback.
struct Cycle
{
    std::int32_t tid;
    std::int64_t targetNs, workNs;
    double finishedMs;
};

class CycleQueue
{
public:
    bool push (Cycle cycle) noexcept
    {
        if (cycle.tid <= 0 || cycle.targetNs <= 0 || cycle.workNs <= 0) return false;
        const auto w = write.load (std::memory_order_relaxed);
        const auto next = (w + 1u) % capacity;
        if (next == read.load (std::memory_order_acquire)) return false;
        cycles[w] = cycle;
        write.store (next, std::memory_order_release);
        return true;
    }

    bool pop (Cycle& cycle) noexcept
    {
        auto r = read.load (std::memory_order_relaxed);
        if (r == write.load (std::memory_order_acquire)) return false;
        cycle = cycles[r];
        read.store ((r + 1u) % capacity, std::memory_order_release);
        return true;
    }
    void discard() noexcept { read.store (write.load (std::memory_order_acquire), std::memory_order_release); }
    static constexpr unsigned capacity = 64;
private:
    static_assert (std::atomic<unsigned>::is_always_lock_free);
    std::array<Cycle, capacity> cycles{};
    std::atomic<unsigned> read {0}, write {0};
};

// Hints are optional. Never call platform services, load symbols, allocate,
// or open/close sessions from the realtime producer.
template <class Backend>
class CycleReporter
{
public:
    explicit CycleReporter (Backend& b) : api (b) {}
    void reset()
    {
        if (thread != 0) api.close();
        thread = 0;
        target = 0;
    }
    bool connected() const noexcept { return thread != 0; }
    bool drain (CycleQueue& q, double now)
    {
        Cycle c{};
        for (unsigned n = 0; n < CycleQueue::capacity && q.pop (c); ++n)
        {
            if (now - c.finishedMs > 100.0) continue;
            if (thread != c.tid)
            {
                reset();
                if (!api.open (c.tid, c.targetNs)) return false;
                thread = c.tid;
                target = c.targetNs;
            }
            if ((target != c.targetNs && !api.update (c.targetNs)) || !api.report (c.workNs))
            {
                reset();
                return false;
            }
            target = c.targetNs;
            lastMs = c.finishedMs;
        }
        if (connected() && now - lastMs > 250.0) reset();
        return true;
    }
private:
    Backend& api;
    std::int32_t thread = 0;
    std::int64_t target = 0;
    double lastMs = 0;
};
}
