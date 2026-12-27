#include "../../Source/UICore/GraphicsQuality.h"
#include <iostream>

using namespace DAW::graphics;

static int visibleUpdates (int displayHz)
{
    PlaybackDisplayClock clock;
    int calls = 0;
    for (int i = 0; i < 10 * displayHz; ++i)
        if (clock.due (i * 1000.0 / displayHz, quality())) ++calls;
    return calls;
}

int main()
{
    if (quality() != Quality::High || fromId (0) != Quality::High
        || fromName ("") != Quality::High || fromName ("unknown") != Quality::High)
        return 1;
    for (const auto q : {Quality::High, Quality::Medium, Quality::Low, Quality::High})
    {
        setQuality (q);
        if (fromName (name (q)) != q || fromId (static_cast<int> (q)) != q
            || quality() != q || visualHz (10) != 10)
            return 2;
        for (const int hz : {30, 60, 90, 120})
        {
            const int expected = q == Quality::High ? hz : q == Quality::Medium ? 30 : 15;
            if (visualHz (hz) != expected || visibleUpdates (hz) != expected * 10) return 3;
        }
    }
    PlaybackDisplayClock clock;
    if (!clock.due (500.0, Quality::Low) || clock.due (501.0, Quality::Low)
        || !clock.due (502.0, Quality::Medium) || clock.due (503.0, Quality::Medium)
        || !clock.due (5000.0, Quality::Medium) || clock.due (5001.0, Quality::Medium))
        return 4;
    clock.reset();
    if (!clock.due (5002.0, Quality::Medium)) return 5;
    std::cout << "PASS graphics defaults, mode changes, cadence, reset and stalls\n";
}
