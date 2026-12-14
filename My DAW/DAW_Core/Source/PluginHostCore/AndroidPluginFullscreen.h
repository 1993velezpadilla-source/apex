#pragma once
#include <JuceHeader.h>
#include "PluginFullscreenOrientation.h"

#if JUCE_ANDROID
namespace DAW
{
// Orientation belongs to the activity, so keep it until the last fullscreen
// plugin releases it. JUCE resizes each fullscreen peer after rotation.
class AndroidPluginFullscreen
{
public:
    AndroidPluginFullscreen() = default;
    AndroidPluginFullscreen(const AndroidPluginFullscreen&) = delete;
    AndroidPluginFullscreen& operator=(const AndroidPluginFullscreen&) = delete;

    void toggle (juce::ResizableWindow& window)
    {
        if (active)
        {
            window.setFullScreen (false);
            release();
        }
        else
        {
            acquireLandscape();
            window.setFullScreen (true);
        }
    }

    void acquireLandscape()
    {
        if (active) return;
        session().acquire();
        active = true;
    }

    void leave (juce::ResizableWindow& window)
    {
        if (active) toggle (window);
    }

    ~AndroidPluginFullscreen() { release(); }
private:
    void release()
    {
        if (! active) return;
        active = false;
        session().release();
    }

    class Session final : private juce::Timer
    {
    public:
        void acquire()
        {
            stopTimer();
            auto& desktop = juce::Desktop::getInstance();
            const auto mask = policy.acquire(desktop.getOrientationsEnabled(),
                                              desktop.getCurrentOrientation());
            if (mask != 0) desktop.setOrientationsEnabled(mask);
        }
        void release()
        {
            const auto mask = policy.release(juce::Time::getMillisecondCounterHiRes());
            if (mask == 0) return;
            juce::Desktop::getInstance().setOrientationsEnabled(mask);
            startTimerHz(30);
        }
    private:
        void timerCallback() override
        {
            auto& desktop = juce::Desktop::getInstance();
            const auto mask = policy.poll(desktop.getCurrentOrientation(),
                                            juce::Time::getMillisecondCounterHiRes());
            if (mask != 0) desktop.setOrientationsEnabled(mask);
            if (!policy.isRestoring()) stopTimer();
        }
        PluginFullscreenOrientation policy;
    };
    static Session& session() { static Session shared; return shared; }
    bool active = false;
};
}
#endif
