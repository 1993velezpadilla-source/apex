#pragma once
#include "GraphicsQuality.h"
#include <juce_core/juce_core.h>

namespace DAW::graphics
{
    // Message-thread only. Call after sampling the meter, never around DSP,
    // peak collection, parameter writes, animation history or user gestures.
    class VisualRepaint
    {
    public:
        bool due() noexcept
        {
            const auto q = quality();
            if (q == Quality::High)
            {
                clock.reset();
                return true;
            }
            return clock.due(juce::Time::getMillisecondCounterHiRes(), Quality::Medium);
        }

    private:
        DisplayClock clock;
    };
}
