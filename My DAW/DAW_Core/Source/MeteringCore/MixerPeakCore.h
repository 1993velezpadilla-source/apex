#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace DAW
{
// One audio producer, one UI consumer. Capture both channels in one exchange:
// a UI frame cannot split a stereo transient or erase the following frame.
// Empty differs from a measured silent block, especially with long callbacks.
class MixerPeakWindow
{
    using Word = std::uint64_t;
    static constexpr Word empty = ~Word(0);
    static_assert(std::atomic<Word>::is_always_lock_free && std::atomic<float>::is_always_lock_free);

public:
    struct Levels { float left, right; };
    static float safe(float v) noexcept { return v > 0.f && std::isfinite(v) ? v : 0.f; }

    void push(float left, float right, float blockSeconds) noexcept
    {
        const Levels in { safe(left), safe(right) };
        duration_.store(blockSeconds, std::memory_order_relaxed);
        auto old = pair_.load(std::memory_order_relaxed);
        for (;;)
        {
            const auto last = decode(old);
            if (old != empty && last.left >= in.left && last.right >= in.right) return;
            const Levels next { std::max(last.left,in.left), std::max(last.right,in.right) };
            Word bits;
            static_assert(sizeof(bits) == sizeof(next));
            std::memcpy(&bits, &next, sizeof(bits));
            if (pair_.compare_exchange_strong(old, bits, std::memory_order_release,
                                             std::memory_order_relaxed)) return;
            // Only the UI can race this publication, by clearing the window.
        }
    }

    float maximum() const noexcept
    {
        const auto p = decode(pair_.load(std::memory_order_relaxed));
        return std::max(p.left,p.right);
    }

    bool consume(float& left, float& right, float& blockSeconds) noexcept
    {
        const auto bits = pair_.exchange(empty, std::memory_order_acquire);
        const auto p = decode(bits);
        left = p.left;
        right = p.right;
        blockSeconds = duration_.load(std::memory_order_relaxed);
        return bits != empty;
    }

private:
    static Levels decode(Word bits) noexcept
    {
        Levels p {};
        if (bits != empty) std::memcpy(&p,&bits,sizeof(p));
        return p;
    }
    std::atomic<Word> pair_ { empty };
    std::atomic<float> duration_ { 0.f };
};

// An exact numeric sample peak for one UI observation interval. Unlike the
// LED release envelope, a lower peak or a silent callback takes effect now.
// An empty poll between long audio callbacks is not a measurement of silence.
struct MixerPeakReadout
{
    static constexpr float floorDb = -160.f;
    static float decibels(float gain) noexcept
    {
        return MixerPeakWindow::safe(gain) > 0.f
            ? std::max(floorDb, 20.f * std::log10(gain)) : floorDb;
    }

    bool missedFrames(double nowMs) const noexcept { return seen_ && nowMs - lastPoll_ > 250.; }
    void advance(double nowMs, bool fresh, float left, float right, float blockSeconds) noexcept
    {
        lastPoll_ = nowMs;
        seen_ = true;
        if (fresh)
        {
            gain = { MixerPeakWindow::safe(left), MixerPeakWindow::safe(right) };
            // Allow for callback jitter, then expire readings if the device stopped.
            expires_ = nowMs + std::max(50., 1.5e3 * std::min(.5f, MixerPeakWindow::safe(blockSeconds)));
        }
        else if (nowMs >= expires_) gain = {};
    }
    float db() const noexcept { return decibels(std::max(gain.left, gain.right)); }
    MixerPeakWindow::Levels gain {};
private:
    double lastPoll_ = 0., expires_ = 0.;
    bool seen_ = false;
};

// UI only. Match the original 60 Hz release and 45-frame hold in elapsed time.
// Sample peaks attack immediately. Between callbacks only the latest measured
// level is supported, never an old peak or an indefinitely cached last value.
struct MixerPeakEnvelope
{
    static constexpr float holdSeconds = .75f;
    static constexpr float releaseDbPerSecond = 32.f;
    static constexpr float peakDecayDbPerSecond = 21.f;
    float level = 0.f, peak = 0.f;

    void advance(float elapsed, bool fresh, float input, float blockSeconds,
                 bool exactReadout = false) noexcept
    {
        const auto dt = MixerPeakWindow::safe(elapsed);
        if (fresh)
        {
            sample_ = MixerPeakWindow::safe(input);
            remaining_ = std::min(.5f, MixerPeakWindow::safe(blockSeconds));
            if (exactReadout) remaining_ = std::max(.05f, 1.5f * remaining_);
        }
        else
        {
            remaining_ = std::max(0.f,remaining_-dt);
            if (remaining_ <= 0.f) sample_ = 0.f;
        }
        if (exactReadout)
        {
            // TrackLens shows the actual interval PK and TP numerically.
            // It has its own HOLD. LED decay belongs only to the ladders.
            level = sample_;
            return;
        }
        level = std::max(sample_, decay(level, releaseDbPerSecond, dt));
        if (fresh && sample_ >= peak)
        {
            peak = sample_;
            hold_ = holdSeconds;
        }
        else
        {
            // Only the part of this frame after the hold counts as decay.
            peak = std::max(level, decay(peak, peakDecayDbPerSecond, std::max(0.f,dt-hold_)));
            hold_ = std::max(0.f,hold_-dt);
        }
    }
private:
    float hold_ = 0.f, remaining_ = 0.f, sample_ = 0.f;
    static float decay(float value, float rate, float dt) noexcept
    {
        if (value == 0.f || dt <= 0.f) return value;
        const float decayed = value * std::exp(-.115129255f * rate * dt);
        return decayed < 1.e-6f ? 0.f : decayed;
    }
};
}
