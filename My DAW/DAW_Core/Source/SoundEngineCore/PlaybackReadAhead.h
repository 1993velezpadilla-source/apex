#pragma once

#include "ApexClipGainFadeCore.h"
#include <array>
#include <cstdint>
#include <limits>

namespace DAW::SoundEngine
{
// Audio-thread owned. Prepare only side-effect-free playback PCM, never
// advance an insert, transport, smoother, mic or writer into the future.
// The caller checks identity routing and steady parameters on EVERY slice.
// Output is the isolated, freshly cleared region before FX and crossfades.
class PlaybackReadAhead final
{
public:
    static constexpr int window = 96;
    static constexpr unsigned capacity = 64;
    struct Cursor { unsigned slot = capacity; };

    struct Source
    {
        std::uint64_t generation;
        const float* left;
        const float* right;
        std::int64_t start, end, length;
        double ratio;
        float gain, pan;
        int fadeIn, fadeOut, inCurve, outCurve;
        bool baked;

        bool matches(const Source& b) const noexcept
        {
            // Pointers are just identity tags. Only read from the CURRENT
            // snapshot passed by the caller, never through a retained address.
            return generation == b.generation && left == b.left && right == b.right
                && start == b.start && end == b.end && length == b.length
                && ratio == b.ratio && gain == b.gain && pan == b.pan
                && fadeIn == b.fadeIn && fadeOut == b.fadeOut
                && inCurve == b.inCurve && outCurve == b.outCurve && baked == b.baked;
        }
    };

    // A discontinuity may reuse positions and even the same PCM addresses.
    void invalidate() noexcept
    {
        for (auto& item : slots) item.used = false;
        hand = 0;
    }

    // false always leaves both outputs intact; use the regular renderer.
    bool read(Cursor& cursor, std::uint64_t block, const Source& src,
              std::int64_t offset, int n, float* dstL, float* dstR) noexcept
    {
        if (n <= 0 || n > 32 || offset < 0 || src.length < n || offset > src.length - n
            || src.length > std::numeric_limits<int>::max()
            || !dstL || !dstR || src.fadeIn < 0 || src.fadeOut < 0
            || src.start < 0 || src.end <= src.start || !src.left || !src.right
            || !(src.ratio > 0.0 && src.ratio <= 64.0))
            return false;

        // Admission never scans the pool. Prefer a normal render to evicting
        // a voice still playing or refilling an unbounded number of windows.
        if (cursor.slot >= capacity || slots[cursor.slot].owner != &cursor)
        {
            const auto candidate = hand;
            hand = (hand + 1) % capacity;
            auto& item = slots[candidate];
            if (item.used && block - item.block <= 1) return false;
            cursor.slot = candidate;
            item.owner = &cursor;
            item.used = false;
        }
        auto& item = slots[cursor.slot];
        const auto pos = offset - item.first;
        if (!item.used || item.block + 1 != block || item.next != offset
            || pos < 0 || pos + n > item.frames || !item.src.matches(src))
        {
            item.src = src;
            item.first = offset;
            item.frames = static_cast<int>(std::min<std::int64_t>(window, src.length - offset));
            fill(item, src);
            item.used = true;
        }
        item.block = block;
        item.next = offset + n;
        const auto index = static_cast<int>(offset - item.first);
        std::copy_n(item.l.data() + index, n, dstL);
        std::copy_n(item.r.data() + index, n, dstR);
        return true;
    }

private:
    struct Slot
    {
        const Cursor* owner = nullptr;
        Source src{};
        std::uint64_t block = 0;
        std::int64_t first = 0, next = 0;
        int frames = 0;
        bool used = false;
        std::array<float, window> l{}, r{};
    };
    std::array<Slot, capacity> slots{};
    unsigned hand = 0;

    static void fill(Slot& item, const Source& src) noexcept
    {
        using Mix = ApexClipGainFadeCore;
        float l, r;
        Mix::panGains(src.pan, src.baked, l, r);
        const int frames = item.frames;
        const auto begin = item.first;
        // The common native-rate interior is contiguous. Preserve the
        // multiply order of mixIdentitySample, including non-unity gain.
        if (src.ratio == 1.0 && begin + frames <= src.end - src.start
            && begin >= src.fadeIn && begin + frames <= src.length - src.fadeOut)
        {
            const auto first = src.start + begin;
            for (int i = 0; i < frames; ++i)
            {
                item.l[i] = 0.0f + (src.left[first + i] * src.gain) * l;
                item.r[i] = 0.0f + (src.right[first + i] * src.gain) * r;
            }
            return;
        }
        // Absolute indexing matches ApexIdentityFallbackReadPlanCore on
        // non-native source rates. Share the read plan and fade across L/R.
        for (int i = 0; i < frames; ++i)
        {
            const int p = static_cast<int>(begin + i);
            const auto delta = std::llround(static_cast<double>(p) * src.ratio);
            if (delta >= src.end - src.start)
            {
                item.l[i] = item.r[i] = 0.0f;
                continue;
            }
            const auto k = src.start + delta;
            const float f = Mix::fade(p, static_cast<int>(src.length),
                                      src.fadeIn, src.fadeOut, src.inCurve, src.outCurve);
            item.l[i] = 0.0f + Mix::mixIdentitySample(src.left[k], src.gain, l, f);
            item.r[i] = 0.0f + Mix::mixIdentitySample(src.right[k], src.gain, r, f);
        }
    }
};
}
