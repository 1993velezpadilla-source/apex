#pragma once
#include <functional>
#include <utility>

namespace DAW {
// JUCE message thread only. At most one boot output and one pending DAW
// open. No work runs on the audio callback. Explicit user actions win.
class BootAudioHandoff
{
public:
    static void begin(std::function<void()> close) { stop = std::move(close); }
    static void whenFree(std::function<void()> open)
    {
        if (stop) pending = std::move(open);
        else open();
    }
    static void finish(bool resume = true)
    {
        auto close = std::exchange(stop, {});
        auto open = std::exchange(pending, {});
        if (close) close();
        if (resume && open) open();
    }
private:
    inline static std::function<void()> stop, pending;
};
}
