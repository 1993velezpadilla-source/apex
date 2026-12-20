#pragma once
#include <JuceHeader.h>
#include "KineticScroll.h"

namespace DAW
{
// For custom surfaces only. Regular JUCE viewports already animate touch
// drags. The owning surface decides which gestures are actually navigation.
class TouchGlide final : private juce::Timer
{
public:
    TouchGlide(juce::Component& c, std::function<void(double)> step)
        : owner(c), advance(std::move(step)) {}

    KineticScroll x, y;
    static double now() { return juce::Time::getMillisecondCounterHiRes(); }

    void stop()
    {
        if (isTimerRunning()) stopTimer();
        x.stop();
        y.stop();
    }

    void release()
    {
        const auto t = now();
        x.release(t);
        y.release(t);
        if (!x.active() && !y.active()) return;
        const auto& desktop = juce::Desktop::getInstance();
        clicks = desktop.getMouseButtonClickCounter();
        wheels = desktop.getMouseWheelMoveCounter();
        startTimerHz(60);
    }

private:
    void timerCallback() override
    {
        const auto& desktop = juce::Desktop::getInstance();
        // A new press anywhere (including a sibling editing a clip), a wheel
        // action, or a hidden panel must yield control before the next frame.
        if (!owner.isShowing() || !owner.isEnabled()
            || desktop.getMouseButtonClickCounter() != clicks
            || desktop.getMouseWheelMoveCounter() != wheels
            || desktop.getNumDraggingMouseSources() != 0)
            return stop();

        juce::Component::SafePointer<juce::Component> alive(&owner);
        advance(now());
        if (alive != nullptr && !x.active() && !y.active()) stopTimer();
    }

    juce::Component& owner;
    const std::function<void(double)> advance;
    int clicks = 0, wheels = 0;
};
}
