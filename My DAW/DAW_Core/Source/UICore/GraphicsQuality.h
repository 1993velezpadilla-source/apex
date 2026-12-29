#pragma once
#include <atomic>
#include <string_view>

namespace DAW::graphics
{
    // Keep persisted IDs stable. Graphics timing never controls audio, meters or touch.
    enum class Quality : int { Low = 1, Medium = 2, High = 3, Lite = 6 };
    inline std::atomic<Quality> activeQuality { Quality::High };

    constexpr Quality fromId (int id) noexcept
    {
        return id == 6 ? Quality::Lite : id == 1 ? Quality::Low : id == 2 ? Quality::Medium : Quality::High;
    }

    constexpr const char* name (Quality q) noexcept
    {
        return q == Quality::Lite ? "Lite" : q == Quality::Low ? "Low" : q == Quality::Medium ? "Medium" : "High";
    }

    constexpr Quality fromName (std::string_view s) noexcept
    {
        return s == "Lite" ? Quality::Lite : s == "Low" ? Quality::Low : s == "Medium" ? Quality::Medium : Quality::High;
    }

    inline Quality quality() noexcept { return activeQuality.load (std::memory_order_relaxed); }
    inline void setQuality (Quality q) noexcept { activeQuality.store (q, std::memory_order_relaxed); }

    inline constexpr int liteId = static_cast<int>(Quality::Lite);
    inline bool isLite() noexcept
    {
       #if defined(APEX_LITE) && APEX_LITE
        return true; // legacy standalone build
       #else
        return quality() == Quality::Lite;
       #endif
    }
    constexpr bool reduced(Quality q) noexcept { return q == Quality::Low || q == Quality::Lite; }
    inline bool reduced() noexcept { return reduced(quality()); }

    // UI selection and effective level are separate. Renderers always see a
    // concrete quality even when the Android device default is selected.
    constexpr int autoId = 4;
    inline bool followsDevice = false; // message thread only
    inline int selectedId() noexcept
    {
        return followsDevice ? autoId : static_cast<int> (quality());
    }

    constexpr Quality androidDefault (int totalMiB, bool lowRam, bool tabS6Lite) noexcept
    {
        if (totalMiB > 0 && totalMiB <= 4096) return Quality::Lite;
        if (lowRam || tabS6Lite) return Quality::Low;
        if (totalMiB > 4096 && totalMiB <= 6144) return Quality::Medium;
        return Quality::High;
    }

    constexpr int preferenceId (std::string_view saved, bool onMobile) noexcept
    {
        if (onMobile && saved != "Lite" && saved != "Low" && saved != "Medium" && saved != "High") return autoId;
        return static_cast<int> (fromName (saved));
    }

    inline void select (int id, Quality deviceDefault) noexcept
    {
        followsDevice = id == autoId;
        setQuality (followsDevice ? deviceDefault : fromId (id));
    }

    // Boost is independent of the selected quality, meters and DSP quality.
    // A worker may read this to cancel obsolete preview work.
    inline constexpr int boostId = 5;
    inline std::atomic<bool> boostEnabled {false};
    inline bool boost() noexcept
    {
       #if defined(APEX_LITE) && APEX_LITE
        return boostEnabled.load (std::memory_order_relaxed);
       #else
        return false;
       #endif
    }
    inline bool trimImages() noexcept { return boost() || reduced(); }

    // Keep a small scroll margin so alternating direction at a screen edge
    // does not constantly destroy and rebuild the same software image.
    constexpr bool nearVisibleBank (int start, int size, int origin, int extent) noexcept
    {
        if (extent <= 0) return true;
        const auto margin = extent / 3;
        const auto offset = static_cast<long long> (start) - origin;
        return size > 0 && offset < static_cast<long long> (extent) + margin
                     && offset + size > -margin;
    }

    inline int visualHz (int originalHz) noexcept
    {
        const auto q = quality();
        if (reduced(q) && originalHz > 15) return 15;
        if (q == Quality::Medium && originalHz > 30) return 30;
        return originalHz;
    }

    // Audio displays follow live data even when decorative motion is throttled.
    inline int analyzerHz(int available) noexcept
    {
        return quality()==Quality::High || available<=30 ? available : 30;
    }

    inline int decorationHz (int hz) noexcept
    {
        // Only cable and orb motion. Do not use for meters or parameter input.
        return boost() && hz > 10 ? 10 : visualHz (hz);
    }

    inline bool retainPixels (int start, int size, int origin, int extent) noexcept
    {
        if (!boost()) return nearVisibleBank (start, size, origin, extent);
        const auto offset = static_cast<long long> (start) - origin;
        // Leave a small margin to avoid releasing and recreating the same
        // image on every tiny direction reversal near a viewport edge.
        const auto margin = extent / 12;
        return extent <= 0 || (size > 0 && offset < static_cast<long long> (extent) + margin
                             && offset + size > -margin);
    }

    // Sample only the latest display state. Never queue catch-up frames
    // when a slow repaint has already missed its deadline.
    class DisplayClock
    {
    public:
        bool due (double nowMs, Quality q) noexcept
        {
            if (q == Quality::High)
            {
                reset();
                return true;
            }
            const double period = 1000.0 / (reduced(q) ? 15.0 : 30.0);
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

    using PlaybackDisplayClock = DisplayClock;
}
