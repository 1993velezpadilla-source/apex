#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace APEX::Genesis
{
// Linked stereo sample-peak limiter. The detector always runs, so a transition
// out of bypass uses the current programme and has no extra warm-up period.
class Limiter
{
public:
    Limiter() noexcept { prepare(48000.0); }

    void prepare(double sampleRate) noexcept
    {
        const double fs = std::isfinite(sampleRate)
                              ? std::clamp(sampleRate, 32000.0, 192000.0) : 48000.0;
        delay = static_cast<int>(std::lround(0.002 * fs));
        const auto pole = [fs](double seconds) { return -std::expm1(-1.0 / (fs * seconds)); };
        fast = pole(0.028);
        slow = pole(0.135);
        activityRate = pole(0.060);
        reset();
    }

    void reset() noexcept
    {
        frames.fill(Frame{});
        head = tail = write = 0;
        envelope = meterGain = 1.0;
        activity = 0.0;
        attack1.reset(delay / 2 + 1);
        attack2.reset(delay - delay / 2 + 1);
    }

    int latency() const noexcept { return delay; }

    void process(float& l, float& r, float driveLinear, float enabledMix) noexcept
    {
        if (!std::isfinite(l)) l = 0.0f;
        if (!std::isfinite(r)) r = 0.0f;
        const float drive = std::isfinite(driveLinear) ? std::max(0.0f, driveLinear) : 1.0f;
        const float mix = std::isfinite(enabledMix) ? std::clamp(enabledMix, 0.0f, 1.0f) : 0.0f;
        const double peak = static_cast<double>(std::max(std::abs(l), std::abs(r))) * drive;

        // Monotone deque over [n-delay, n]. Ring slots are reused immediately
        // after expiry. Each index is inserted and removed at most once.
        if (head != tail && indices[head] == write) head = (head + 1) & mask;
       #if APEX_DSP_OPTIMIZED
        // Every peak at or below the ceiling requests exactly unity.
        // Such peaks can never displace a limiting peak. Keep the delay,
        // detector timing and both attack averages active on every frame.
        if (peak > ceiling)
       #endif
        {
            while (head != tail && frames[indices[(tail - 1) & mask]].peak <= peak)
                tail = (tail - 1) & mask;
            indices[tail] = write;
            tail = (tail + 1) & mask;
        }
        frames[write] = Frame{peak, l, r, drive};
        if (++write > static_cast<std::size_t>(delay)) write = 0;
        const auto& out = frames[write];

        const double maxPeak = head == tail ? 0.0 : frames[indices[head]].peak;
        const double requested = maxPeak > ceiling ? ceiling / maxPeak : 1.0;
        // Sustained reduction slows recovery. A single transient recovers
        // quickly without repeatedly opening on every bass half-cycle.
        activity += activityRate * (std::min(1.0, 8.0 * (1.0 - requested)) - activity);
        if (activity < 1.0e-15) activity = 0.0;
        if (requested < envelope)
            envelope = requested;
        else
        {
            const double rate = fast + activity * (slow - fast);
            envelope += rate * (requested - envelope);
            if (requested - envelope < 1.0e-12) envelope = requested;
        }

        // Cascaded moving averages form a triangular attack with exactly
        // delay+1 taps. Every contributing gain saw this output frame in
        // its detector window, so the smoothed gain still bounds its peak.
        double gain = std::clamp(attack2.push(attack1.push(envelope)), 0.0, 1.0);
        if (out.peak * gain > ceiling) gain = ceiling / out.peak; // roundoff guard
        meterGain = (1.0 - mix) + mix * gain;
        if (mix <= 0.0f)
        {
            l = out.l;
            r = out.r;
            return;
        }
        const double scale = (1.0 - mix) + mix * gain * out.drive;
        l = static_cast<float>(out.l * scale);
        r = static_cast<float>(out.r * scale);
    }

    // Positive dB of attenuation, excluding drive. Read at meter cadence.
    float reductionDb() const noexcept
    {
        return meterGain >= 1.0 - 1.0e-10 ? 0.0f
            : static_cast<float>(-20.0 * std::log10(std::max(1.0e-8, meterGain)));
    }

private:
    static constexpr std::size_t capacity = 512, mask = capacity - 1;
    static constexpr double ceiling = 0.8912509083747864; // -1 dBFS, rounded down to float
    struct Frame { double peak; float l, r, drive; };

    struct Average
    {
        std::array<double, 193> values{};
        int size = 0, pos = 0;
        double sum = 0.0, invSize = 0.0;
        void reset(int count) noexcept
        {
            size = count;
            pos = 0;
            values.fill(1.0);
            sum = count;
            invSize = 1.0 / count;
        }
        double push(double value) noexcept
        {
            sum += value - values[pos];
            values[pos] = value;
            if (++pos == size) pos = 0;
            return sum * invSize;
        }
    };

    std::array<Frame, capacity> frames{};
    std::array<std::size_t, capacity> indices{};
    std::size_t head = 0, tail = 0, write = 0;
    int delay = 0;
    double fast = 0.0, slow = 0.0, activityRate = 0.0;
    double envelope = 1.0, activity = 0.0, meterGain = 1.0;
    Average attack1, attack2;
};
}
