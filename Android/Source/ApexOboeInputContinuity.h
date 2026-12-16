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

enum class CaptureResult { failed, standard, lowLatency };

// Only called at the initial open. The caller closes each rejected candidate
// before trying another, with the same device ID, rate, preset and format.
template<class Open>
int openCapture(int requested, bool autoMic, Open open)
{
    const auto initial = open(requested);
    if (!autoMic || requested != 2 || initial == CaptureResult::lowLatency)
        return requested;
    const auto mono = open(1);
    if (mono == CaptureResult::lowLatency ||
        (initial == CaptureResult::failed && mono != CaptureResult::failed))
        return 1;
    // Keep stereo if neither path is fast. Failure propagates to JUCE's
    // existing format retry via the final stream's openedOk().
    if (initial != CaptureResult::failed)
        open(requested);
    return requested;
}

// Observe device output failures only, on the telemetry thread (250 ms).
// Ignore the first second. A pair of underruns within two seconds can
// trigger a single one-burst request. Never chase load on a healthy stream.
class OutputGuard
{
public:
    int observe(int xruns, int current, int burst, int capacity, int rate) noexcept
    {
        if (attempted_ || xruns < 0) return 0;
        if (warmup_ > 0 || xruns < last_)
        {
            if (warmup_ > 0) --warmup_;
            last_ = xruns;
            window_ = 0;
            return 0;
        }
        const int delta = xruns - last_;
        last_ = xruns;
        if (delta == 0)
        {
            if (window_ > 0) --window_;
            return 0;
        }
        if (delta == 1 && !window_) { window_ = 8; return 0; }
        window_ = 0;
        if (rate <= 0 || burst <= 0 || burst > 3LL * rate / 1000 ||
            current != burst || capacity < 2LL * burst) return 0;
        attempted_ = true;
        return 2 * burst;
    }
private:
    int warmup_ = 5, last_ = 0, window_ = 0;
    bool attempted_ = false;
};

// Input starts before output. Trim a possible backlog once, before the
// very first delivered sample. Account for grouped output callbacks.
// Never drop frames to chase the queue during monitoring or recording.
class StartupInput
{
public:
    void reset() noexcept { pending_ = true; }
    void delivered(int frames) noexcept { if (frames > 0) pending_ = false; }
    template<class Stream, class Sample>
    void prime(Stream& stream, Sample* scratch, int capacity, int frames, int outputBurst) noexcept
    {
        if (!pending_) return;
        const auto available = stream.getAvailableFrames();
        const int burst = stream.getFramesPerBurst();
        if (!available || burst <= 0 || capacity <= 0 || frames <= 0 || scratch == nullptr)
            return;
        const int queued = available.value();
        if (queued <= 0) return;
        pending_ = false;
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
