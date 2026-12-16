#pragma once
#include <algorithm>
#include <numeric>

namespace apex_oboe {
// Small live blocks cap DSP work. Let the device schedule its own callbacks
// and split them in MainComponent without a lookahead/reblocking FIFO.
// Keep the fixed-block contract for explicitly selected large mix buffers.
constexpr bool nativeCadence(int frames) noexcept
{
    return frames > 0 && frames <= 256;
}
constexpr int defaultLiveBlock = 128;

// Input starts before output. Trim a possible backlog once, before the
// very first delivered sample. Account for grouped output callbacks.
// Never drop frames to chase the queue during monitoring or recording.
class StartupInput
{
public:
    void reset() noexcept { pending_ = true; }
    template<class Stream, class Sample>
    void prime(Stream& stream, Sample* scratch, int capacity, int frames, int outputBurst) noexcept
    {
        if (!pending_) return;
        pending_ = false;
        const auto available = stream.getAvailableFrames();
        const int burst = stream.getFramesPerBurst();
        if (!available || burst <= 0 || capacity <= 0 || frames <= 0 || scratch == nullptr)
            return;
        const int queued = available.value();
        if (queued <= frames) return;
        // With equal endpoint bursts, fixed callbacks can consume up to
        // frames + burst - gcd(frames,burst) before the next input burst.
        // Retain a quarter of that common unit for phase jitter. Unknown
        // or mismatched endpoint cadence keeps the original full margin.
        const int common = outputBurst == burst ? std::gcd(frames, burst) : 0;
        const int margin = burst - common + (common + 3) / 4;
        if (queued - frames <= margin) return;
        const int excess = std::min(capacity, queued - frames - margin);
        (void) stream.read(scratch, excess, 0);
    }
private:
    bool pending_ = true;
};

// Bounded transition at valid/missing boundaries only. No heap, no delay on
// contiguous valid audio, and no replay of stale buffers. State persists across
// arbitrary callback boundaries, including repeated completely empty reads.
class InputContinuity
{
public:
    explicit InputContinuity(int transitionFrames = 24) noexcept
        : span_(std::max(1, transitionFrames)) {}
    void reset() noexcept
    {
        remaining_ = 0;
        last_ = anchor_ = 0.0f;
        valid_ = false;
    }
    void process(float* data, int frames, int received) noexcept
    {
        if (data == nullptr || frames <= 0) return;
        received = std::clamp(received, 0, frames);
        segment(data, received, true);
        segment(data + received, frames - received, false);
    }
private:
    void segment(float* p, int count, bool valid) noexcept
    {
        if (count <= 0) return;
        if (valid != valid_)
        {
            valid_ = valid;
            anchor_ = last_;
            remaining_ = span_;
        }
        int i = 0;
        while (i < count && remaining_ > 0)
        {
            // Zero slope at both boundaries. A one-frame hole at 48 kHz
            // now attenuates a steady input by ~0.5% instead of ~4.2%.
            const float x = static_cast<float>(span_ - remaining_ + 1) / static_cast<float>(span_);
            const float t = x * x * (3.0f - 2.0f * x);
            const float target = valid ? p[i] : 0.0f;
            p[i] = anchor_ * (1.0f - t) + target * t;
            --remaining_;
            ++i;
        }
        if (!valid)
            std::fill(p + i, p + count, 0.0f);
        last_ = p[count - 1];
    }
    int span_, remaining_ = 0;
    float last_ = 0.0f, anchor_ = 0.0f;
    bool valid_ = false;
};
}
