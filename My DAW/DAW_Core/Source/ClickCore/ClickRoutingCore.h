#pragma once
#include <JuceHeader.h>
#include "ClickTailAccumulatorCore.h"

namespace DAW {

class ClickRoutingCore
{
public:
    void prepare(int blockSize, int maxClickSamples = 4096)
    {
        clickBus_.setSize(2, juce::jmax(1, blockSize), false, true, true);
        activeSamples_ = 0;
        anyContent_ = false;
        carried_ = false;
        tails_.prepare(maxClickSamples);
    }

    void clear(int numSamples) noexcept
    {
        activeSamples_ = numSamples > 0 && numSamples <= clickBus_.getNumSamples()
            ? numSamples : 0;
        if (activeSamples_ > 0)
            clickBus_.clear(0, activeSamples_);
        anyContent_ = false;
        carried_ = false;
    }

    void addClickAtOffset(int sampleOffset, const float* clickSample, int clickSampleLength, float gain) noexcept
    {
        if (clickSample == nullptr || clickSampleLength <= 0) return;
        const int busLen = activeSamples_;
        if (sampleOffset < 0 || sampleOffset >= busLen) return;

        const int copyLen = juce::jmin(clickSampleLength, busLen - sampleOffset);
        if (copyLen <= 0 || clickSampleLength - copyLen > tails_.capacity()) return;
        carryTailIntoBlock();

        for (int ch = 0; ch < 2; ++ch)
        {
            float* dst = clickBus_.getWritePointer(ch, sampleOffset);
            for (int s = 0; s < copyLen; ++s)
                dst[s] += clickSample[s] * gain;
        }

        // Accumulate every overlapping remainder on the chronological
        // device timeline. No retained sample pointers or voice stealing.
        if (copyLen < clickSampleLength)
            tails_.add(clickSample + copyLen, clickSampleLength - copyLen, gain);
        anyContent_ = true;
    }

    /** Consume pending samples exactly once per valid active block. */
    void carryTailIntoBlock() noexcept
    {
        if (activeSamples_ <= 0 || carried_) return;
        carried_ = true;
        if (tails_.consume(clickBus_.getWritePointer(0), clickBus_.getWritePointer(1),
                           activeSamples_))
            anyContent_ = true;
    }

    void sumIntoOutput(float* outL, float* outR, int numSamples, const float* gainRamp = nullptr) const noexcept
    {
        if (!anyContent_ || numSamples <= 0) return;
        if (numSamples > activeSamples_) return;
        if (gainRamp != nullptr)
        {
            // C9: fade the click with the engine's transport fade ramp so a
            // transport stop/start cannot hard-cut a click burst.
            const auto* busL = clickBus_.getReadPointer(0);
            const auto* busR = clickBus_.getReadPointer(1);
            for (int s = 0; s < numSamples; ++s)
            {
                if (outL) outL[s] += busL[s] * gainRamp[s];
                if (outR) outR[s] += busR[s] * gainRamp[s];
            }
            return;
        }
        if (outL) juce::FloatVectorOperations::add(outL, clickBus_.getReadPointer(0), numSamples);
        if (outR) juce::FloatVectorOperations::add(outR, clickBus_.getReadPointer(1), numSamples);
    }

    bool hasContent() const noexcept { return anyContent_; }

private:
    juce::AudioBuffer<float> clickBus_;
    int activeSamples_ { 0 };
    bool anyContent_ { false };
    bool carried_ { false };
    ClickTailAccumulatorCore tails_;
};

} // namespace DAW
