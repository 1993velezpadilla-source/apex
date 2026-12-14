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

    void acquireLandscape(bool restoreOpeningOrientation = false)
    {
        if (active) return;
        auto& desktop = juce::Desktop::getInstance();
        if (users++ == 0)
        {
            if (!restoring)
            {
                previous = desktop.getOrientationsEnabled();
                openingOrientation = desktop.getCurrentOrientation();
            }
            restoring = false;
            ++generation;
            restoreOnExit = false;
            desktop.setOrientationsEnabled (juce::Desktop::rotatedClockwise
                                  | juce::Desktop::rotatedAntiClockwise);
        }
        restoreOnExit = restoreOnExit || restoreOpeningOrientation;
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
        if (--users != 0) return;
        auto& desktop = juce::Desktop::getInstance();
        if (restoreOnExit && (previous & openingOrientation) != 0)
        {
            restoring = true;
            const auto token = ++generation;
            desktop.setOrientationsEnabled(openingOrientation);
            finishRestore(token, 0);
        }
        else desktop.setOrientationsEnabled(previous);
    }
    static void finishRestore(unsigned token, int attempts)
    {
        juce::Timer::callAfterDelay(75, [token, attempts]
        {
            if (!restoring || users != 0 || token != generation) return;
            auto& desktop = juce::Desktop::getInstance();
            if (desktop.getOrientationsEnabled() != openingOrientation)
            {
                restoring = false;
                return;
            }
            if (desktop.getCurrentOrientation() != openingOrientation && attempts < 30)
            {
                finishRestore(token, attempts + 1);
                return;
            }
            restoring = false;
            desktop.setOrientationsEnabled(previous);
        });
    }
    bool active = false;
    inline static bool restoreOnExit = false, restoring = false;
    inline static unsigned generation = 0;
    inline static int openingOrientation = juce::Desktop::upright;
    inline static int users = 0, previous = juce::Desktop::allOrientations;
};
}
#endif
