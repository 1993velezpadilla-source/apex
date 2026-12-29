#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace apex::vocaltune::transfer
{
// Bound a take to four minutes and the source buffer to 48 MB, including
// high-rate sessions. Allocation belongs to the control thread.
constexpr int maxSamples = 12000000;
constexpr std::int64_t maxPosition = std::int64_t{1} << 50;
inline bool validRate(double rate) noexcept { return rate >= 8000. && rate <= 384000.; }
inline bool validPosition(std::int64_t time) noexcept { return time > -maxPosition && time < maxPosition; }
inline int capacity(double rate) noexcept
{
    return validRate(rate) ? std::min(maxSamples, static_cast<int>(rate * 240.)) : 0;
}

// APEX may split a callback for automation. Its shared host clock still
// refers to sample zero of the original block. Only offset the local insert.
struct SliceClock
{
    int offset = 0;

    std::int64_t position(std::int64_t block) const noexcept
    {
        return validPosition(block) ? block + offset : block;
    }

    struct Scope
    {
        explicit Scope(SliceClock* target, int value) noexcept
            : clock(target), previous(target ? target->offset : 0)
        {
            if (clock) clock->offset = value;
        }
        ~Scope() { if (clock) clock->offset = previous; }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    private:
        SliceClock* clock;
        int previous;
    };
};

struct Audio
{
    double rate = 0.;
    std::int64_t start = 0;
    std::vector<float> samples;
    // Assigned off the audio thread. Identity survives address reuse after
    // the old correction is reclaimed between two device callbacks.
    static std::uint64_t nextId() noexcept
    {
        static std::atomic<std::uint64_t> counter{0};
        return ++counter;
    }
    std::uint64_t id = nextId();
};

// The audio callback is the only writer. The worker takes ownership after
// the callback has released its read guard. UI reads only the atomic count.
struct Capture
{
    explicit Capture(double rate) : audio{rate, 0, std::vector<float>(static_cast<size_t>(capacity(rate)))} {}

    Audio audio;
    std::atomic<int> count{0};
    bool discarded = false; // Control thread only, under Transfer's mutex.

    // Return false on full, stop, seek or loop. Never splice unrelated time
    // ranges into the same take, or capture an earlier pitch correction.
    bool append(const float* left, const float* right, int frames, std::int64_t time,
                bool playing, double rate) noexcept
    {
        const int used = count.load(std::memory_order_relaxed);
        if (rate != audio.rate) return false;
        if (!playing || !validPosition(time)) return used == 0;
        if (used == 0) audio.start = time;
        if (time != audio.start + used) return false;
        const int length = std::min(frames, static_cast<int>(audio.samples.size()) - used);
        for (int i = 0; i < length; ++i)
        {
            const auto mono = right ? left[i] * .5f + right[i] * .5f : left[i];
            audio.samples[static_cast<size_t>(used+i)] = std::isfinite(mono) ? mono : 0.f;
        }
        count.store(used + length, std::memory_order_release);
        return used + length < static_cast<int>(audio.samples.size());
    }
};

// Add (tuned mono - original mono) at the capture's absolute host position.
// Retain the stereo side signal. Never retain a render pointer beyond a block.
class Playback
{
public:
    void reset() noexcept { *this = {}; }

    void process(const Audio* correction, float* left, float* right, int frames,
                 std::int64_t time, double rate, bool offline) noexcept
    {
        if (!validRate(rate) || !validPosition(time)) { reset(); return; }
        const auto current = correction ? correction->id : 0;
        const bool contiguous = !offline && next_ == time && rate_ == rate;
        // Only ramp a live render change. Offline bounces, transport starts
        // and seeks always get the exact requested sample on their first frame.
        if (!contiguous) remaining_ = 0;
        else if (id_ != current)
        {
            from_ = last_;
            remaining_ = length_ = static_cast<int>(std::lround(.003 * rate));
        }
        next_ = offline ? maxPosition : time + frames;
        rate_ = rate;
        id_ = current;
        if (!correction && remaining_ == 0) { last_ = 0.f; return; }

        const auto size = correction ? correction->samples.size() : 0;
        const double step = correction ? correction->rate / rate : 1.;
        const double first = correction ? static_cast<double>(time) * step - static_cast<double>(correction->start) : 0.;
        if (correction)
            end_ = (static_cast<double>(correction->start) + static_cast<double>(size)) / step;
        if (static_cast<double>(time) >= end_ || (correction && first + frames * step <= 0.))
        {
            remaining_ = 0;
            last_ = 0.f;
            return;
        }

       #if APEX_DSP_OPTIMIZED
        // At the native rate, fully covered blocks already land on integer samples.
        // Preserve the interpolator for rate conversion, boundaries and edit ramps.
        if (correction && rate == correction->rate && remaining_ == 0 && frames > 0
            && first >= 0. && first + frames <= static_cast<double>(size))
        {
            const float* delta = correction->samples.data() + static_cast<size_t>(first);
            for (int i = 0; i < frames; ++i)
                if (delta[i] != 0.f)
                {
                    left[i] += delta[i];
                    if (right) right[i] += delta[i];
                }
            last_ = delta[frames-1];
            return;
        }
       #endif
        for (int i = 0; i < frames; ++i)
        {
            const double pos = first + i * step;
            float delta = 0.f;
            if (correction && pos >= 0. && pos < static_cast<double>(size))
            {
                const auto index = static_cast<size_t>(pos);
                const float a = correction->samples[index];
                const float b = correction->samples[std::min(index + 1, size - 1)];
                delta = a + static_cast<float>(pos - static_cast<double>(index)) * (b - a);
            }
            if (remaining_ > 0)
            {
                // Bypass/removal can finish a ramp only inside the old take.
                if (static_cast<double>(time + i) < end_ && (!correction || pos >= 0.))
                    delta += (from_ - delta) * (static_cast<float>(remaining_) / static_cast<float>(length_));
                --remaining_;
            }
            last_ = delta;
            if (delta == 0.f) continue;
            left[i] += delta;
            if (right) right[i] += delta;
        }
    }

private:
    std::int64_t next_ = maxPosition;
    std::uint64_t id_ = 0;
    double rate_ = 0., end_ = 0.;
    int remaining_ = 0, length_ = 0;
    float from_ = 0.f, last_ = 0.f;
};
}
