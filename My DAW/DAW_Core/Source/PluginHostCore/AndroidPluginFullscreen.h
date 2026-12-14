#pragma once
#include <JuceHeader.h>

#if JUCE_ANDROID
namespace DAW
{
// Orientation belongs to the activity, so keep it until the last fullscreen
// plugin releases it. JUCE resizes each fullscreen peer after rotation.
class AndroidPluginFullscreen
{
public:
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
        auto& desktop = juce::Desktop::getInstance();
        if (users++ == 0)
        {
            previous = desktop.getOrientationsEnabled();
            desktop.setOrientationsEnabled (juce::Desktop::rotatedClockwise
                                  | juce::Desktop::rotatedAntiClockwise);
        }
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
        if (--users == 0) juce::Desktop::getInstance().setOrientationsEnabled (previous);
    }
    bool active = false;
    inline static int users = 0, previous = juce::Desktop::allOrientations;
};
}
#endif
