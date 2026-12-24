#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace DAW {

// All route types use the same envelope for both channels. The hardware
// period is independent of the scratch capacity and of short loop slices.
class ConnectionGainRampCore
{
public:
    void prepare(double sampleRate, int maxBlockSize, int deviceFrames = 0)
    {
        const double rate = std::isfinite(sampleRate) && sampleRate > 0.0 ? sampleRate : 44100.0;
        // Interpolate at least one typical 120 Hz pointer interval. At larger
        // device periods bridge the entire interval between target updates.
        glideFrames_ = std::max(deviceFrames > 0 ? deviceFrames : maxBlockSize,
                                std::max(1, int(std::round(rate / 120.0))));
        coefficient_ = -std::expm1(-1.0 / (rate * 0.0045));
        ramp_.resize(static_cast<size_t>(std::max(1, maxBlockSize)));
        reset(getCurrentGain());
    }

    void reset(float gain) noexcept
    {
        target_ = interpolated_ = first_ = output_ = std::isfinite(gain) ? gain : 0.f;
        remaining_ = 0;
        increment_ = 0.0;
    }

    const float* generate(float targetGain, int numSamples) noexcept
    {
        if (numSamples <= 0 || numSamples > getCapacity()) return nullptr;
        if (std::isfinite(targetGain) && targetGain != target_)
        {
            target_ = targetGain;
            remaining_ = glideFrames_;
            increment_ = (target_ - interpolated_) / glideFrames_;
        }

        // Preserve position and slope on reversals. A single pole acting
        // directly on control steps changes slope instantly at each block.
        // Double precision also prevents stalling a few ulps short of unity.
        int s = 0;
        while (s < numSamples && (remaining_ || output_ != target_ || first_ != target_))
        {
            if (remaining_ > 0)
                interpolated_ = --remaining_ == 0 ? target_ : interpolated_ + increment_;
            first_ += (interpolated_ - first_) * coefficient_;
            output_ += (first_ - output_) * coefficient_;
            if (remaining_ == 0 && std::abs(output_ - target_) < 1.e-8
                                && std::abs(first_ - target_) < 1.e-8)
                first_ = output_ = target_;
            ramp_[static_cast<size_t>(s++)] = static_cast<float>(output_);
        }
        std::fill(ramp_.data() + s, ramp_.data() + numSamples, static_cast<float>(target_));
        return ramp_.data();
    }

    float getCurrentGain() const noexcept { return static_cast<float>(output_); }
    int getCapacity() const noexcept { return static_cast<int>(ramp_.size()); }

private:
    double target_ = 1.0, interpolated_ = 1.0, first_ = 1.0, output_ = 1.0;
    double increment_ = 0.0, coefficient_ = 1.0;
    int remaining_ = 0, glideFrames_ = 1;
    std::vector<float> ramp_;
};

} // namespace DAW
