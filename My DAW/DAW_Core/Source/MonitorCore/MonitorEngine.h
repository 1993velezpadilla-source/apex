#pragma once
#include <JuceHeader.h>
#include "MonitorStateModel.h"
#include "DimMuteMonoProcessor.h"
#include "MonitorFxChain.h"
#include "SpeakerSetManager.h"

namespace DAW {

/**
 * MonitorEngine — the control-room signal processor.
 *
 * Signal flow (monitor path only — never touches render/export):
 *
 *   [render tap L/R]
 *       → MonitorFxChain  (speaker correction, headphone EQ — future)
 *       → DimMuteMonoProcessor  (dim / mute / mono / gain)
 *       → SpeakerSet trim
 *       → monitor meter tap
 *       → hardware output
 *
 * The render tap is captured BEFORE calling processMonitorPath().
 * This engine modifies the hardware output in-place.
 */
class MonitorEngine
{
public:
    void prepare(double sampleRate, int blockSize, const MonitorStateModel* state = nullptr,
                 const SpeakerSetManager* speakers = nullptr) noexcept
    {
        dimMuteMono_.prepare(sampleRate, blockSize, state);
        fxChain_.prepare(sampleRate, blockSize);
        speakerTrimSmoother_.reset(sampleRate, 0.010);
        const float initialTrim = state && speakers
            ? speakers->getTrimGainLinear(state->activeSpeakerSet.load(std::memory_order_relaxed)) : 1.0f;
        speakerTrimSmoother_.setCurrentAndTargetValue(initialTrim);
    }

    void releaseResources() noexcept
    {
        fxChain_.releaseResources();
    }

    void processMonitorPath(float* L, float* R, int numSamples,
                            const MonitorStateModel& state,
                            const SpeakerSetManager& speakers) noexcept
    {
        // 1. Monitor FX (speaker correction etc.) — bypassed in v1
        const bool fxBypassed = state.monitorFxBypassed.load(std::memory_order_relaxed);
        fxChain_.process(L, R, numSamples, fxBypassed);

        // 2. Dim / mute / mono / monitor gain
        dimMuteMono_.process(L, R, numSamples, state);

        // 3. Speaker set trim — per-sample smoothed to prevent zipper on change
        {
            const int activeSet = state.activeSpeakerSet.load(std::memory_order_relaxed);
            const float rawTrim = speakers.getTrimGainLinear(activeSet);
            speakerTrimSmoother_.setTargetValue(rawTrim);
            for (int i = 0; i < numSamples; ++i)
            {
                const float g = speakerTrimSmoother_.getNextValue();
                L[i] *= g;
                if (R != L) R[i] *= g;
            }
        }

        // 4. Monitor meter peaks (UI reads these on its timer)
        float peakL = 0.0f, peakR = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            float al = std::abs(L[i]);
            float ar = std::abs(R[i]);
            if (al > peakL) peakL = al;
            if (ar > peakR) peakR = ar;
        }
        state.meterPeakL.store(peakL, std::memory_order_relaxed);
        state.meterPeakR.store(peakR, std::memory_order_relaxed);
    }

private:
    DimMuteMonoProcessor dimMuteMono_;
    MonitorFxChain       fxChain_;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> speakerTrimSmoother_;
};

} // namespace DAW
