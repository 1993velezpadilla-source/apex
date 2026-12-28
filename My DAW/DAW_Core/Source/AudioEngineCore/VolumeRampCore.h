#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>
#if defined(APEX_LITE) && APEX_LITE
#include <cstdint>
#include "../MeteringCore/LiteSamplePeak.h"
#endif

namespace DAW {

// ============================================================================
// VolumeRampCore — Per-track per-sample smoother for volume + pan.
//
// Eliminates zipper noise from block-rate volume/pan changes. Generates a
// per-sample ramp from the previous output value to the current target,
// using a one-pole IIR (tau = 5ms by default).
//
// Contract:
//   - Audio thread: call processBlock() with a buffer to apply ramped gain
//   - UI thread: setTargetVolume() and setTargetPan() (atomic, relaxed)
//   - Must be prepared before processBlock() is called
//   - One instance per track
//
// Pattern follows PitchSmootherCore (same per-sample ramp model).
// ============================================================================
class VolumeRampCore
{
public:
    VolumeRampCore() = default;

    void prepare(double sampleRate, int maxBlockSize)
    {
        sampleRate_     = juce::jmax(1.0, sampleRate);
        maxBlockSize_   = juce::jmax(1, maxBlockSize);
        validSamples_ = 0;
        smoothingCoeff_ = computeSmoothingCoefficient();
       #if defined(APEX_LITE) && APEX_LITE
        flatSamples_ = 0;
       #endif

        leftRamp_.resize ((size_t) maxBlockSize_, 0.0f);
        rightRamp_.resize((size_t) maxBlockSize_, 0.0f);

        // Initialize smoothed values to the current targets to avoid an
        // initial fade-in on the first block.
        smoothedVolume_ = targetVolume_.load(std::memory_order_relaxed);
        smoothedPan_    = targetPan_   .load(std::memory_order_relaxed);
    }

    void reset()
    {
        validSamples_ = 0;
       #if defined(APEX_LITE) && APEX_LITE
        flatSamples_ = 0;
       #endif
        smoothedVolume_ = targetVolume_.load(std::memory_order_relaxed);
        smoothedPan_    = targetPan_   .load(std::memory_order_relaxed);
        std::fill(leftRamp_ .begin(), leftRamp_ .end(), 0.0f);
        std::fill(rightRamp_.begin(), rightRamp_.end(), 0.0f);
    }

    // UI thread setters — lock-free via atomic relaxed store
    void setTargetVolume(float newVolume) noexcept
    {
        targetVolume_.store(juce::jmax(0.0f, newVolume),
                            std::memory_order_relaxed);
    }

    void setTargetPan(float newPan) noexcept
    {
        targetPan_.store(juce::jlimit(-1.0f, 1.0f, newPan),
                         std::memory_order_relaxed);
    }

    // Audio thread — generate per-sample ramps for left/right gains
    // After this returns, leftRamp_[s] and rightRamp_[s] hold the gain
    // for sample s. Caller multiplies sample by ramp[s].
    void generateRamps(int numSamples)
    {
        // Buffers are pre-allocated to worstCaseBlock (8192) in prepare().
        // Never resize in the audio callback — this would allocate heap memory.
        // Defensive clamp: if the device delivers more samples than the
        // prepared capacity (ASIO4ALL can exceed the reported block size),
        // process only the prepared range instead of writing out of bounds.
        const int safeSamples = juce::jlimit(0, (int) leftRamp_.size(), numSamples);
        validSamples_ = safeSamples;
        jassert(safeSamples == numSamples);

        const float vTarget = targetVolume_.load(std::memory_order_relaxed);
        const float pTarget = targetPan_   .load(std::memory_order_relaxed);

       #if defined(APEX_LITE) && APEX_LITE
        // Reuse only the prefix last written with these exact targets.
        // A ramp in flight is never cached, even if its final value settled.
        if (flatSamples_ >= safeSamples && flatSamples_ > 0
            && smoothedPan_ == pTarget && smoothedVolume_ == vTarget
            && std::signbit(smoothedVolume_) == std::signbit(vTarget))
            return;
        flatSamples_ = 0;
       #endif
        const bool panSettled = std::abs(pTarget - smoothedPan_) < 1.0e-5f;
        const bool volSettled = std::abs(vTarget - smoothedVolume_) < 1.0e-5f;
        if (panSettled && volSettled)
        {
           #if defined(APEX_LITE) && APEX_LITE
            flatSamples_ = safeSamples;
           #endif
            smoothedPan_ = pTarget;
            smoothedVolume_ = vTarget;
            const float panAngle = (smoothedPan_ + 1.0f) * 0.25f
                                   * juce::MathConstants<float>::pi;
            const float left = smoothedVolume_ * std::cos(panAngle);
            const float right = smoothedVolume_ * std::sin(panAngle);
            std::fill(leftRamp_.begin(), leftRamp_.begin() + safeSamples, left);
            std::fill(rightRamp_.begin(), rightRamp_.begin() + safeSamples, right);
            return;
        }

        for (int s = 0; s < safeSamples; ++s)
        {
            // One-pole IIR smoother — same pattern as PitchSmootherCore
            smoothedVolume_ += (vTarget - smoothedVolume_) * (float) smoothingCoeff_;
            smoothedPan_    += (pTarget - smoothedPan_)    * (float) smoothingCoeff_;

            // Equal-power pan law per-sample
            const float panAngle = (smoothedPan_ + 1.0f) * 0.25f
                                   * juce::MathConstants<float>::pi;
            leftRamp_ [s] = smoothedVolume_ * std::cos(panAngle);
            rightRamp_[s] = smoothedVolume_ * std::sin(panAngle);
        }
    }

    // Audio thread — apply pre-generated ramps to a stereo buffer
    // Generates ramps then multiplies in-place
    void applyToStereoBuffer(float* leftChannel,
                             float* rightChannel,
                             int    numSamples)
    {
        generateRamps(numSamples);

        for (int s = 0; s < validSamples_; ++s)
        {
            leftChannel [s] *= leftRamp_ [s];
            rightChannel[s] *= rightRamp_[s];
        }
    }

    struct StereoPeaks { float left, right; };

    // Measure exactly the stereo samples sent to the next stage. The
    // capacity may be 8192 even when only 32 samples are rendered.
    StereoPeaks applyAndMeasure(float* left, float* right, int frames)
    {
       #if defined(APEX_LITE) && APEX_LITE
        // A caller can present a mono alias or partially overlapping views.
        // Those need both multiplies to finish before either peak is read.
        const auto l = reinterpret_cast<std::uintptr_t>(left);
        const auto r = reinterpret_cast<std::uintptr_t>(right);
        if (frames > 0 && (l > r ? l - r : r - l) / sizeof(float) >= static_cast<std::uintptr_t>(frames))
        {
            generateRamps(frames);
            return { lite::samplePeak<true>(left, validSamples_, leftRamp_.data(), left),
                     lite::samplePeak<true>(right, validSamples_, rightRamp_.data(), right) };
        }
       #endif
        applyToStereoBuffer(left, right, frames);
        StereoPeaks peak { 0.0f, 0.0f };
        for (int i = 0; i < validSamples_; ++i)
        {
            peak.left  = std::max(peak.left,  std::abs(left[i]));
            peak.right = std::max(peak.right, std::abs(right[i]));
        }
        return peak;
    }

    // Read-only accessors for metering after applying gain
    // Caller can use peak of leftRamp_/rightRamp_ for metering
    const float* getLeftRamp()  const noexcept { return leftRamp_ .data(); }
    const float* getRightRamp() const noexcept { return rightRamp_.data(); }

    // Returns the LAST sample value of the ramp — useful for metering display
    float getCurrentLeftGain() const noexcept
    {
        return validSamples_ == 0 ? 0.0f : leftRamp_[(size_t) validSamples_ - 1];
    }

    float getCurrentRightGain() const noexcept
    {
        return validSamples_ == 0 ? 0.0f : rightRamp_[(size_t) validSamples_ - 1];
    }

private:
    double computeSmoothingCoefficient() const noexcept
    {
        // tau = 5ms — fast enough that user fader moves feel responsive,
        // slow enough to eliminate zipper. Same as audio engineering
        // standard for fader smoothing in pro DAWs.
        constexpr double tau = 0.005;
        return 1.0 - std::exp(-1.0 / juce::jmax(1.0, sampleRate_ * tau));
    }

    double sampleRate_     = 44100.0;
    int    maxBlockSize_   = 512;
    int    validSamples_ = 0;
   #if defined(APEX_LITE) && APEX_LITE
    int flatSamples_ = 0;
   #endif
    double smoothingCoeff_ = 1.0;

    // UI-thread-writable, audio-thread-readable
    std::atomic<float> targetVolume_ { 1.0f };
    std::atomic<float> targetPan_    { 0.0f };

    // Audio-thread-only state
    float smoothedVolume_ = 1.0f;
    float smoothedPan_    = 0.0f;

    // Per-sample ramp buffers
    std::vector<float> leftRamp_;
    std::vector<float> rightRamp_;
};

} // namespace DAW
