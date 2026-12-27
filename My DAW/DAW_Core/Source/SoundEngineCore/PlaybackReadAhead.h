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
    // Android can deliver e.g. 240, 256 or 960 frames even with 2048
    // selected. Anything >= window renders directly into checked clip
    // scratch. Only shorter slices ever touch the 96-frame cache.
    static constexpr int maxDirectFrames = 2048;
    static constexpr bool acceptsBlock(int n) noexcept
    {
        return n > 0 && n <= maxDirectFrames;
    }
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

    // Rendered vocals can be replaced or bypassed independently of the file
    // generation. Never cache these pointers or reuse a sample across slices,
    // even for tiny callbacks. The current publication owns both channels.
    static bool readDirect(const Source& src, std::int64_t offset, int n,
                           float* dstL, float* dstR) noexcept
    {
        if (!validSlice(src, offset, n, dstL, dstR)) return false;
        render(src, offset, n, dstL, dstR);
        return true;
    }

    // false always leaves both outputs intact; use the regular renderer.
    bool read(Cursor& cursor, std::uint64_t block, const Source& src,
              std::int64_t offset, int n, float* dstL, float* dstR) noexcept
    {
        if (!validSlice(src, offset, n, dstL, dstR)) return false;

        // A full native delivery has no tail to save. Render into isolated
        // clip scratch directly, without taking a slot or copying a window.
        if (n >= window)
        {
            render(src, offset, n, dstL, dstR);
            return true;
        }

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
        // A 64+32 split consumes one window. Consecutive 64-frame deliveries
        // can also consume the remaining 32 before refilling, without
        // computing the same 32 samples twice or waiting on another callback.
        int prefix = 0;
        if (item.used && item.block + 1 == block && item.next == offset
            && pos >= 0 && pos < item.frames && item.src.matches(src))
        {
            prefix = std::min(n, item.frames - static_cast<int>(pos));
            std::copy_n(item.l.data() + pos, prefix, dstL);
            std::copy_n(item.r.data() + pos, prefix, dstR);
        }
        if (prefix < n)
        {
            item.src = src;
            item.first = offset + prefix;
            item.frames = static_cast<int>(std::min<std::int64_t>(window, src.length - item.first));
            render(src, item.first, item.frames, item.l.data(), item.r.data());
            std::copy_n(item.l.data(), n - prefix, dstL + prefix);
            std::copy_n(item.r.data(), n - prefix, dstR + prefix);
            item.used = true;
        }
        item.block = block;
        item.next = offset + n;
        return true;
    }

private:
    static bool validSlice(const Source& src, std::int64_t offset, int n,
                           const float* dstL, const float* dstR) noexcept
    {
        return acceptsBlock(n) && offset >= 0 && src.length >= n && offset <= src.length - n
            && src.length <= std::numeric_limits<int>::max()
            && dstL && dstR && src.fadeIn >= 0 && src.fadeOut >= 0
            && src.start >= 0 && src.end > src.start && src.left && src.right
            && src.ratio > 0.0 && src.ratio <= 64.0;
    }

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

    static void render(const Source& src, std::int64_t begin, int frames,
                       float* dstL, float* dstR) noexcept
    {
        using Mix = ApexClipGainFadeCore;
        float l, r;
        Mix::panGains(src.pan, src.baked, l, r);
        // The common native-rate interior is contiguous. Preserve the
        // multiply order of mixIdentitySample, including non-unity gain.
        if (src.ratio == 1.0 && begin + frames <= src.end - src.start
            && begin >= src.fadeIn && begin + frames <= src.length - src.fadeOut)
        {
            const auto first = src.start + begin;
            for (int i = 0; i < frames; ++i)
            {
                dstL[i] = 0.0f + (src.left[first + i] * src.gain) * l;
                dstR[i] = 0.0f + (src.right[first + i] * src.gain) * r;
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
                dstL[i] = dstR[i] = 0.0f;
                continue;
            }
            const auto k = src.start + delta;
            const float f = Mix::fade(p, static_cast<int>(src.length),
                                      src.fadeIn, src.fadeOut, src.inCurve, src.outCurve);
            dstL[i] = 0.0f + Mix::mixIdentitySample(src.left[k], src.gain, l, f);
            dstR[i] = 0.0f + Mix::mixIdentitySample(src.right[k], src.gain, r, f);
        }
    }
};
}
