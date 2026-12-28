#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <cmath>
#include <vector>

namespace DAW {

class MuteFadeCore
{
public:
    void prepare(double sampleRate, int maxBlockSize)
    {
        sampleRate_ = juce::jmax(1.0, sampleRate);
       #if defined(APEX_LITE) && APEX_LITE
        // Initial construction can receive the device period. Match the
        // engine's prepared capacity, as sends read the entire callback.
        maxBlockSize_ = juce::jmax(8192, maxBlockSize);
       #else
        maxBlockSize_ = juce::jmax(1, maxBlockSize);
       #endif
        smoothingCoeff_ = computeSmoothingCoefficient();
        ramp_.resize((size_t) maxBlockSize_, currentGain_);
       #if defined(APEX_LITE) && APEX_LITE
        flatSamples_ = 0;
       #endif
    }

    void reset(bool muted) noexcept
    {
        currentGain_ = muted ? 0.0f : 1.0f;
        targetGain_ = currentGain_;
        std::fill(ramp_.begin(), ramp_.end(), currentGain_);
       #if defined(APEX_LITE) && APEX_LITE
        flatSamples_ = (int) ramp_.size();
        hasRenderedGain_ = true;
       #endif
    }

    const float* generate(bool muted, int numSamples)
    {
        // Buffer is pre-allocated to maxBlockSize in prepare(). Never resize in audio callback.
        // Defensive clamp: if the device delivers more samples than the
        // prepared capacity, process only the prepared range instead of
        // writing out of bounds (heap corruption -> zipper/corrupted audio).
        const int safeSamples = juce::jmin(numSamples, (int) ramp_.size());
        jassert(safeSamples == numSamples);
        targetGain_ = muted ? 0.0f : 1.0f;
       #if defined(APEX_LITE) && APEX_LITE
        // New strips can already be muted on the first audio block. Never
        // leak an initial fade from unity. Re-prepare keeps a live fade.
        if (!hasRenderedGain_ && safeSamples > 0)
        {
            currentGain_ = targetGain_;
            hasRenderedGain_ = true;
        }
        // Only a whole, constant prefix at exactly 0 or 1 is reusable.
        // Preserve the original float recurrence for every transition.
        if (currentGain_ == targetGain_ && safeSamples <= flatSamples_)
            return ramp_.data();
        flatSamples_ = currentGain_ == targetGain_ ? safeSamples : 0;
       #endif

        // At a fixed point every remaining sample is identical. A float
        // unmute can stall just short of unity, so preserve the actual gain.
        for (int s = 0; s < safeSamples; ++s)
        {
            const float previous = currentGain_;
            currentGain_ += (targetGain_ - currentGain_) * (float) smoothingCoeff_;
            if (std::abs(currentGain_ - targetGain_) < 1.0e-6f)
                currentGain_ = targetGain_;
            const float value = std::sqrt(juce::jlimit(0.0f, 1.0f, currentGain_));
            if (currentGain_ == previous)
            {
                std::fill(ramp_.begin() + s, ramp_.begin() + safeSamples, value);
                break;
            }
            ramp_[(size_t) s] = value;
        }

        return ramp_.data();
    }

   #if defined(APEX_LITE) && APEX_LITE
    // Only at an unrelated project or render boundary, with callbacks
    // drained. Keep the storage, but wait for the actual solo/mute decision.
    void beginIndependentPass() noexcept
    {
        hasRenderedGain_ = false;
        flatSamples_ = 0;
    }

    // Query after generate(). A fade that reaches unity mid-block still
    // contains non-unity samples. A stalled unmute is not unity either.
    bool isUnityBlock(int numSamples) const noexcept
    {
        return numSamples > 0 && numSamples <= flatSamples_
            && currentGain_ == 1.0f && targetGain_ == 1.0f;
    }
   #endif

    bool isFullyMuted() const noexcept
    {
       #if defined(APEX_LITE) && APEX_LITE
        // Called after generate(). The ramp towards zero is monotone.
        // A silent last sample does not imply a silent first sample.
        return targetGain_ == 0.f && currentGain_ == 0.f
            && !ramp_.empty() && ramp_.front() == 0.f;
       #else
        return targetGain_ == 0.0f && currentGain_ <= 1.0e-5f;
       #endif
    }

private:
    double computeSmoothingCoefficient() const noexcept
    {
        constexpr double tau = 0.005;
        return 1.0 - std::exp(-1.0 / juce::jmax(1.0, sampleRate_ * tau));
    }

    double sampleRate_ = 44100.0;
    int maxBlockSize_ = 512;
    double smoothingCoeff_ = 1.0;
    float currentGain_ = 1.0f;
    float targetGain_ = 1.0f;
   #if defined(APEX_LITE) && APEX_LITE
    int flatSamples_ = 0;
    bool hasRenderedGain_ = false;
   #endif
    std::vector<float> ramp_;
};

} // namespace DAW
