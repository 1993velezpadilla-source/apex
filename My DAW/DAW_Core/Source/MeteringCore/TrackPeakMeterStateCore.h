#pragma once
#include "MixerPeakCore.h"
#include "TruePeakMeterCore.h"

namespace DAW {

// A Track owns its taps for its entire lifetime. Audio never consults a map
// of selected IDs, and TrackLens never drains the mixer strip's peak window.
class TrackPeakMeterStateCore
{
public:
    struct Snapshot
    {
        float samplePeakDb = -120.f, truePeakDb = -120.f, peakHoldDb = -120.f;
        bool clipped = false;
        float inputDb = -120.f, sidechainDb = -120.f;
    };

    // Message thread. An epoch prevents joining samples from different
    // selections when metering is re-enabled between two callbacks.
    void setWatching(bool watch) noexcept
    {
        if (watch == watching()) return;
        if (watch) clearDisplay();
        epoch_.fetch_add(1, std::memory_order_release);
    }

    bool watching() const noexcept { return (epoch_.load(std::memory_order_relaxed) & 1u) != 0; }

    void resetSession() noexcept
    {
        resetHold();
        clearDisplay();
        epoch_.fetch_add(2, std::memory_order_release);
    }

    void resetHold() noexcept { hold_.store(0.f, std::memory_order_relaxed); }

    // Audio thread. Keep the sample hold for all tracks. Only interpolate
    // the channel that is open in TrackLens. A meter-only mic preview and
    // the real output have independent filter histories and are never summed.
    void publish(const float* left, const float* right, int count, float seconds,
                 float peakL, float peakR, bool preview = false,
                 float scaleL = 1.f, float scaleR = 1.f) noexcept
    {
        if (!left || !right || count < 1) return;
        const float sample = std::max(MixerPeakWindow::safe(peakL), MixerPeakWindow::safe(peakR));
        float best = sample;
        const auto epoch = epoch_.load(std::memory_order_acquire);
        if ((epoch & 1u) != 0)
        {
            auto& tap = preview ? mic_ : output_;
            if (tap.epoch != epoch)
            {
                tap = {};
                tap.epoch = epoch;
            }
            best = std::max(best, tap.left.push(left, count, scaleL));
            best = std::max(best, tap.right.push(right, count, scaleR));
            window_.push(sample, best, seconds);
            if (preview) inputs_.push(sample, 0.f, seconds);
        }
        if (best > hold_.load(std::memory_order_relaxed))
            hold_.store(best, std::memory_order_relaxed);
    }

    // Show the signal entering the channel separately, even with a closed
    // gate or fader. A key input must never appear as audible programme.
    void publishInputs(const float* left, const float* right, int count, float seconds,
                       const juce::AudioBuffer<float>* key = nullptr) noexcept
    {
        if (!watching() || !left || !right || count < 1) return;
        float peak = 0.f;
        for (int i = 0; i < count; ++i)
            peak = std::max(peak, std::max(std::abs(left[i]), std::abs(right[i])));
        const float side = key && key->getNumChannels() && key->getNumSamples() >= count
            ? key->getMagnitude(0, count) : 0.f;
        inputs_.push(peak, side, seconds);
    }

    Snapshot read(float elapsed) noexcept
    {
        update(window_, sample_, true_, elapsed, true);
        update(inputs_, input_, sidechain_, elapsed);
        const auto held = hold_.load(std::memory_order_relaxed);
        return { db(sample_.level), db(true_.level), db(held), held >= 1.f,
                 db(input_.level), db(sidechain_.level) };
    }

private:
    static float db(float peak) noexcept { return juce::Decibels::gainToDecibels(peak, -120.f); }

    static void update(MixerPeakWindow& window, MixerPeakEnvelope& a,
                       MixerPeakEnvelope& b, float elapsed, bool exactReadout = false) noexcept
    {
        float l, r, seconds;
        const bool fresh = window.consume(l, r, seconds);
        a.advance(elapsed, fresh, l, seconds, exactReadout);
        b.advance(elapsed, fresh, r, seconds, exactReadout);
    }

    void clearDisplay() noexcept
    {
        float l, r, seconds;
        window_.consume(l, r, seconds);
        inputs_.consume(l, r, seconds);
        sample_ = true_ = input_ = sidechain_ = {};
    }

    struct Tap { TruePeakMeterCore::Stream left, right; unsigned epoch = 0; };
    Tap output_, mic_;
    std::atomic<unsigned> epoch_{0};
    std::atomic<float> hold_{0.f};
    MixerPeakWindow window_, inputs_;
    MixerPeakEnvelope sample_, true_, input_, sidechain_;
};
} // namespace DAW
