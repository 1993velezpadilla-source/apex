#pragma once
#include <algorithm>
#include <cstdint>

namespace DAW::ClipPreviewRaster
{
    // Keep a two-sample-per-logical-pixel preview in stable resize buckets.
    // Only the Clip Properties bitmap is reduced. Source peaks remain available
    // at their full resolution to the arranger and automation editor.
    inline constexpr int height = 512;
    inline constexpr int maxWidth = 2048;

    constexpr int width(int logicalWidth, int peakCount) noexcept
    {
        const int target = std::clamp(logicalWidth, 1, maxWidth / 2) * 2;
        return std::min(peakCount, ((target + 255) / 256) * 256);
    }

    struct Peak { float low, high; };

    // Map in display order, applying gains BEFORE reduction. An impulse at
    // either edge of a bucket survives even with a reversed, faded clip.
    template <typename Gain>
    inline Peak sample(const float* lows, const float* highs, int count,
                       int x, int columns, bool reverse, Gain gain) noexcept
    {
        const int first = static_cast<int>(std::int64_t(x) * count / columns);
        const int end = static_cast<int>(std::int64_t(x + 1) * count / columns);
        Peak result { 0.0f, 0.0f };
        for (int i = first; i < end; ++i)
        {
            const int index = reverse ? count - 1 - i : i;
            const float scale = gain(i, count);
            result.low = std::min(result.low, lows[index] * scale);
            result.high = std::max(result.high, highs[index] * scale);
        }
        return result;
    }
}
