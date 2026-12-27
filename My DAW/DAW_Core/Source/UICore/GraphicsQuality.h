#pragma once
#include <atomic>
#include <string_view>

namespace DAW::graphics
{
    // Local display preference only. Never use these rates for DSP, transport or input.
    enum class Quality : int { Low = 1, Medium = 2, High = 3 };
    inline std::atomic<Quality> activeQuality { Quality::High };

    constexpr Quality fromId (int id) noexcept
    {
        return id == 1 ? Quality::Low : id == 2 ? Quality::Medium : Quality::High;
    }

    constexpr const char* name (Quality q) noexcept
    {
        return q == Quality::Low ? "Low" : q == Quality::Medium ? "Medium" : "High";
    }

    constexpr Quality fromName (std::string_view s) noexcept
    {
        return s == "Low" ? Quality::Low : s == "Medium" ? Quality::Medium : Quality::High;
    }

    inline Quality quality() noexcept { return activeQuality.load (std::memory_order_relaxed); }
    inline void setQuality (Quality q) noexcept { activeQuality.store (q, std::memory_order_relaxed); }

    inline int visualHz (int originalHz) noexcept
    {
        const auto q = quality();
        if (q == Quality::Low && originalHz > 15) return 15;
        if (q == Quality::Medium && originalHz > 30) return 30;
        return originalHz;
    }

    // Subsample only the moving line during playback. Keep the most recent
    // transport position, never queue catch-up frames after a slow repaint.
    class PlaybackDisplayClock
    {
    public:
        bool due (double nowMs, Quality q) noexcept
        {
            if (q == Quality::High)
            {
                reset();
                return true;
            }
            const double period = 1000.0 / (q == Quality::Low ? 15.0 : 30.0);
            if (q != previous || nowMs < nextMs - period - 1.0 || nowMs >= nextMs + period)
            {
                previous = q;
                nextMs = nowMs + period;
                return true;
            }
            if (nowMs + 0.5 < nextMs) return false;
            nextMs += period;
            return true;
        }

        void reset() noexcept { previous = Quality::High; }

    private:
        double nextMs = 0.0;
        Quality previous = Quality::High;
    };
}
