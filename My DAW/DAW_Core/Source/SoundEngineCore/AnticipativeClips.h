#pragma once
#include "PlaybackReadAhead.h"
#include <atomic>
#include <memory>

namespace DAW::SoundEngine
{
// One realtime reader queues work for one independent background producer.
// Only immutable dry PCM is eligible. The normal clip reader is always the
// fallback, including on seeks or if the worker misses its deadline.
class AnticipativeClips final
{
    using Source = PlaybackReadAhead::Source;
    static constexpr unsigned lanes = 8;
    static constexpr int pageSize = 4096;
    static_assert(std::atomic<bool>::is_always_lock_free);
    struct Page
    {
        // When pending is set only the worker may write PCM or release pin.
        // The address, key and bounds stay immutable until it clears pending.
        std::atomic<bool> pending {false};
        std::shared_ptr<const void> pin;
        std::int64_t first = 0;
        int size = 0;
        bool valid = false;
        Source key{};
        std::uint64_t epoch = 0;
        std::array<float, pageSize> l{}, r{};
    };
    struct Lane
    {
        std::uint64_t owner = 0, block = 0;
        Page pages[2];
    };
    std::array<Lane, lanes> pool{};
    unsigned hand = 0;
    std::uint64_t serial = 0, epoch = 1;

public:
    struct Cursor { unsigned lane = lanes; std::uint64_t owner = 0; };
    void invalidate() noexcept { ++epoch; }

    // Called only by the worker. Never signal a condition or wait from audio.
    bool produce() noexcept
    {
        bool didWork = false;
        for (auto& lane : pool)
            for (auto& p : lane.pages)
            {
                if (!p.pending.load(std::memory_order_acquire)) continue;
                didWork = true;
                p.valid = true;
                for (int i = 0; i < p.size; i += PlaybackReadAhead::maxDirectFrames)
                {
                    const int n = std::min(p.size - i, PlaybackReadAhead::maxDirectFrames);
                    if (!PlaybackReadAhead::readDirect(p.key, p.first + i, n,
                                                       p.l.data() + i, p.r.data() + i))
                    {
                        p.valid = false;
                        break;
                    }
                }
                p.pin.reset();
                p.pending.store(false, std::memory_order_release);
            }
        return didWork;
    }

    template<class T>
    bool read(Cursor& cursor, std::uint64_t block, const Source& src,
              const std::shared_ptr<const T>& snapshot, std::int64_t offset,
              int n, float* left, float* right) noexcept
    {
        if (!snapshot || !left || !right || !PlaybackReadAhead::acceptsBlock(n)
            || offset < 0 || src.length < n || offset > src.length - n
            || src.length > std::numeric_limits<int>::max()) return false;
        // A straight native-rate copy costs less than a trip through the pool.
        if (src.ratio == 1.0 && offset >= src.fadeIn
            && offset + n <= src.length - src.fadeOut) return false;
        if (cursor.lane >= lanes || pool[cursor.lane].owner != cursor.owner)
        {
            const unsigned candidate = hand;
            hand = (hand + 1) % lanes;
            auto& lane = pool[candidate];
            if (lane.owner && block - lane.block <= 1) return false;
            cursor = {candidate, ++serial};
            lane.owner = serial;
        }
        auto& lane = pool[cursor.lane];
        lane.block = block;
        // Do not evict a pending page. Late jobs can finish after a seek but
        // only the current epoch, exact source and absolute range may hit.
        Page* spare = nullptr;
        Page* hit = nullptr;
        std::int64_t next = offset + n;
        // Iterate by address in the clip, not by physical page. Otherwise
        // the second half of the ring could get submitted again every block.
        Page* pages[] { &lane.pages[0], &lane.pages[1] };
        if (pages[0]->first > pages[1]->first) std::swap(pages[0], pages[1]);
        for (auto* page : pages)
        {
            auto& p = *page;
            const bool pending = p.pending.load(std::memory_order_acquire);
            const auto end = p.first + p.size;
            if ((pending || p.valid) && p.epoch == epoch && src.matches(p.key)
                && end > offset && p.first <= next)
            {
                if (!pending && p.first <= offset && end >= offset + n) hit = &p;
                next = std::max(next, end);
            }
            else if (!pending) spare = &p;
        }
        if (spare && next < src.length
            && (src.ratio != 1.0 || next < src.fadeIn || next >= src.length - src.fadeOut))
        {
            spare->key = src;
            spare->epoch = epoch;
            spare->first = next;
            spare->size = static_cast<int>(std::min<std::int64_t>(pageSize, src.length - next));
            // pin is always empty here. The worker alone drops the reference.
            spare->pin = snapshot;
            spare->pending.store(true, std::memory_order_release);
        }
        if (!hit) return false;
        const auto k = offset - hit->first;
        std::copy_n(hit->l.data() + k, n, left);
        std::copy_n(hit->r.data() + k, n, right);
        return true;
    }
};
}
