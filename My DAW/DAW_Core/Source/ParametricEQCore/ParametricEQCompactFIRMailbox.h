#pragma once
#include "ParametricEQCompactFIR.h"
#include <atomic>
#include <memory>

namespace APEX::ParametricEQ
{
// Single producer / single consumer. Each slot has an exclusive owner:
// Free -> Writing -> Ready -> Reading -> Free.
// Worker owns allocation/destruction. Audio holds current/next leases
// until their final read. All teardown requires quiescence.
template<int P> class CompactFirMailbox final
{
public:
    using Plan = CompactFirPlan<P>;
    struct Matrix final
    {
        Plan ll, lr, rl, rr;
        bool crossfeed;
        explicit Matrix(const LinearPhaseKernels& k)
            : ll(k.ll.data()), lr(k.lr.data()), rl(k.rl.data()), rr(k.rr.data()),
              crossfeed(k.hasCrossfeed) {}
    };
    struct Lease
    {
        int slot = -1;
        std::uint64_t generation = 0;
        const Matrix* matrix = nullptr;
        explicit operator bool() const noexcept { return matrix != nullptr; }
    };
    static_assert(std::atomic<unsigned>::is_always_lock_free,
                  "Publication requires lock-free slot flags");
    // Worker only. No waiting when the consumer holds every slot.
    bool publish(const LinearPhaseKernels& k, std::uint64_t generation)
    {
        for (auto& s : slots_)
        {
            unsigned expected = Free;
            if (!s.owner.compare_exchange_strong(expected, Writing,
                    std::memory_order_acq_rel, std::memory_order_relaxed))
                continue;
            try
            {
                s.matrix = std::make_unique<const Matrix>(k);
                s.generation = generation;
                s.owner.store(Ready, std::memory_order_release);
                return true;
            }
            catch (...)
            {
                s.owner.store(Free, std::memory_order_release);
                throw;
            }
        }
        return false;
    }
    // Audio only. Pick the oldest ready generation. No allocation or spin.
    // A slot observed Ready cannot change until this single consumer claims it.
    Lease acquire() noexcept
    {
        int selected = -1;
        std::uint64_t generation = 0;
        for (int i=0; i<3; ++i)
        {
            auto& s = slots_[static_cast<std::size_t>(i)];
            if (s.owner.load(std::memory_order_acquire) == Ready
                && (selected < 0 || s.generation < generation))
            {
                selected = i;
                generation = s.generation;
            }
        }
        if (selected < 0) return {};
        auto& s = slots_[static_cast<std::size_t>(selected)];
        s.owner.store(Reading, std::memory_order_relaxed);
        return {selected, generation, s.matrix.get()};
    }
    // Audio only, after the last read. No object destruction on audio.
    void release(Lease& lease) noexcept
    {
        if (!lease) return;
        auto& s = slots_[static_cast<std::size_t>(lease.slot)];
        lease = {};
        s.owner.store(Free, std::memory_order_release);
    }
    CompactFirMailbox() = default;
    CompactFirMailbox(const CompactFirMailbox&) = delete;
    CompactFirMailbox& operator=(const CompactFirMailbox&) = delete;
private:
    enum : unsigned { Free, Writing, Ready, Reading };
    struct Slot
    {
        std::atomic<unsigned> owner { Free };
        std::unique_ptr<const Matrix> matrix;
        std::uint64_t generation = 0;
    };
    std::array<Slot,3> slots_{};
};
} // namespace APEX::ParametricEQ
