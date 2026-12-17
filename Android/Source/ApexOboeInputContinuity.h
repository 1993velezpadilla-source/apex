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
    void prime(Stream& stream, Sample* scratch, int capacity, int frames, int outputBurst,
               int captureClock = 0, int clientRate = 0) noexcept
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
        // The optional resampling stream converts the available frame count
        // but passes through the underlying burst. Do not take a GCD between
        // different clocks. Reserve one input period in client units, rounded up.
        const bool converted = captureClock > 0 && clientRate > 0 && captureClock != clientRate;
        const auto margin = converted
            ? (1LL * burst * clientRate + captureClock - 1) / captureClock
            : burst - common + (common + 3) / 4;
        if (queued - frames <= margin) return;
        const int excess = std::min(capacity, queued - frames - static_cast<int>(margin));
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

// The input and USB sink may advance at different rates. Poll on the existing
// timing worker only. An isolated delay, first burst or unknown measurement
// cannot arm the correction. Values are client frames, not queue capacities.
class MicBacklog
{
public:
    int observe(int queued, int burst, int callback, int capacity, int rate,
                int shortReads, bool enabled) noexcept
    {
        const bool interrupted = lastShorts_ != shortReads;
        lastShorts_ = shortReads;
        const int observed = std::max(burst, callback);
        const int group = std::max(observed, group_);
        group_ = observed;
        if (!enabled || rate < 8000 || rate > 192000 || burst <= 0 || callback <= 0 ||
            group > rate / 80 || capacity <= 0 || queued < 0 || queued > capacity ||
            shortReads < 0 || interrupted)
        {
            high_ = 0;
            active_ = false;
            return 0;
        }
        if (queued <= group * 2)
            active_ = false;
        if (queued >= group * 3)
        {
            if (++high_ >= 4) { active_ = true; high_ = 4; }
        }
        else high_ = 0;
        if (!active_) return 0;
        // One additional frame spread across 1024..4096 output samples.
        if (queued >= group * 6) return 1024;
        if (queued >= group * 4) return 1536;
        return queued >= group * 3 ? 2048 : 4096;
    }
private:
    int lastShorts_ = -1, group_ = 0, high_ = 0;
    bool active_ = false;
};

// Single producer, private to each Oboe input session. The exact-rate path
// does not copy, delay or interpolate input. Only a sustained, measured
// excess can provide lookahead. Both channels share one phase and read plan.
class MicSlew
{
public:
    void reset() noexcept
    {
        held_ = phase_ = period_ = adjusted_ = holdOff_ = 0;
        previous_[0] = previous_[1] = 0;
    }
    int adjusted() const noexcept { return adjusted_; }
    int held() const noexcept { return held_; }
    int request(int frames, int storage, int channels, int period) noexcept
    {
        frames_ = frames;
        channels_ = channels;
        if (frames <= 0 || frames > 8192 || channels < 1 || channels > 2 || storage < frames)
        {
            held_ = phase_ = period_ = 0;
            return requested_ = frames;
        }
        holdOff_ = std::max(0, holdOff_ - frames);
        if (period_ == 0 && holdOff_ == 0 && period >= 1024 && period <= 4096 &&
            storage >= frames + 2 - held_)
            period_ = period;
        // Remainder from the last interpolation belongs to the next block.
        // On return to neutral it replaces one read, never a recorded frame.
        requested_ = std::max(0, frames + (period_ > 0 ? 2 : 0) - held_);
        return requested_;
    }

    int process(float* const* planes, int received) noexcept
    {
        if (frames_ <= 0) return 0;
        received = std::clamp(received, 0, requested_);
        if (period_ == 0 && held_ == 0) return received;
        const int available = held_ + received;
        const int count = std::min(frames_, available);
        const bool complete = period_ > 0 && available >= frames_ + 2;
        const int steps = complete ? std::min(count, period_ - phase_) : 0;
        const bool wraps = complete && phase_ + steps == period_;
        const int consumed = count + (wraps ? 1 : 0);
        const int remainder = available - consumed;
        for (int ch = 0; ch < channels_; ++ch)
        {
            float* const data = planes[ch];
            std::copy_n(tail_[ch], held_, scratch_);
            std::copy_n(data, received, scratch_ + held_);
            const float scale = complete ? 1.f / static_cast<float>(period_) : 0.f;
            for (int i = 0; i < steps; ++i)
            {
                const float a = i == 0 ? previous_[ch] : scratch_[i - 1];
                const float b = scratch_[i], c = scratch_[i+1], d = scratch_[i+2];
                const float t = static_cast<float>(phase_ + i) * scale;
                // Cubic Lagrange interpolation on [-1, 0, 1, 2].
                data[i] = b + t * ((c - b) + (t - 1.f) *
                    (0.5f * (a - 2.f*b + c) + (t + 1.f) * ((d - a) + 3.f*(b - c)) / 6.f));
            }
            if (!complete && phase_ > 0 && count > 1)
            {
                // A partial read can remove the lookahead without costing
                // any output. Ease the outstanding fraction back to zero.
                const float fraction = static_cast<float>(phase_) / static_cast<float>(period_);
                for (int i = 0; i < count - 1; ++i)
                {
                    const float t = fraction * static_cast<float>(count - 1 - i) / static_cast<float>(count - 1);
                    data[i] = scratch_[i] + t * (scratch_[i+1] - scratch_[i]);
                }
                data[count-1] = scratch_[count-1];
            }
            else
                std::copy_n(scratch_ + steps + (wraps ? 1 : 0), count - steps, data + steps);
            if (consumed > 0) previous_[ch] = scratch_[consumed - 1];
            std::copy_n(scratch_ + consumed, remainder, tail_[ch]);
        }
        held_ = remainder;
        phase_ += steps;
        if (wraps) ++adjusted_;
        if (!complete && period_ != 0) holdOff_ = 96000;
        if (!complete || wraps) phase_ = period_ = 0;
        return count;
    }
private:
    float scratch_[8194], tail_[2][2] {}, previous_[2] {};
    int held_ = 0, phase_ = 0, period_ = 0, adjusted_ = 0, holdOff_ = 0;
    int frames_ = 0, channels_ = 0, requested_ = 0;
};
}
