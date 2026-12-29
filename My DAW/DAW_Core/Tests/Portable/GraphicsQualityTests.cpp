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
    // A scroll cache keeps all visible channels plus a small look-ahead.
    static_assert (nearVisibleBank (0, 1, 0, 0));
    static_assert (nearVisibleBank (0, 120, 0, 600));
    static_assert (!nearVisibleBank (0, 100, 300, 600));
    static_assert (!nearVisibleBank (1100, 80, 300, 600));
    static_assert (nearVisibleBank (1099, 80, 300, 600));
    for (int x = 0; x < 32 * 100; ++x)
    {
        int retained = 0;
        for (int i = 0; i < 32; ++i)
        {
            const bool near = nearVisibleBank (100 * i, 100, x, 600);
            if (100 * i < x + 600 && 100 * (i + 1) > x && !near) return 10;
            retained += near ? 1 : 0;
        }
        if (retained > 11) return 11;
    }
    static_assert (androidDefault (0, false, true) == Quality::Low); // SM-P610
    static_assert (androidDefault (0, false, false) == Quality::High);
    static_assert (androidDefault (8192, true, false) == Quality::Low);
    static_assert (androidDefault (4008348 / 1024, false, false) == Quality::Lite);
    static_assert (androidDefault (4096, false, false) == Quality::Lite);
    static_assert (androidDefault (4097, false, false) == Quality::Medium);
    static_assert (androidDefault (6144, false, false) == Quality::Medium);
    static_assert (androidDefault (6145, false, false) == Quality::High);
    static_assert (preferenceId ("Auto", false) == 3);
    static_assert (preferenceId ("", false) == 3);
    static_assert (preferenceId ("", true) == autoId);
    static_assert (preferenceId ("bad", true) == autoId);
    select (preferenceId ("Auto", true), androidDefault (3800, false, false));
    if (selectedId() != autoId || quality() != Quality::Lite || visualHz (60) != 15) return 6;
    static_assert (androidDefault (2048,true,false)==Quality::Lite);
    static_assert (preferenceId ("Lite",true)==liteId && preferenceId ("Lite",false)==liteId);
    // Selecting Lite must survive desktop relaunch with its High default,
    // and changing back must restore the classic editors on either platform.
    for (bool mobile : { false, true })
    {
        const auto defaultQuality = mobile ? Quality::Lite : Quality::High;
        for (int id : { liteId, 1, 2, 3, liteId, 3 })
        {
            select (id, defaultQuality);
            const auto saved = name(quality());
            select (preferenceId("", mobile), defaultQuality);
            select (preferenceId(saved, mobile), defaultQuality);
            if (selectedId()!=id || quality()!=fromId(id) || followsDevice) return 12;
            if (trimImages() != (id == 1 || id == liteId)) return 14;
           #if defined(APEX_LITE) && APEX_LITE
            if (!isLite()) return 15; // Standalone Lite always uses its own editors.
           #else
            if (isLite() != (id == liteId)) return 15;
           #endif
        }
    }
    select(autoId,Quality::Lite);
    if (!isLite() || !reduced() || !trimImages()) return 13;
    select (preferenceId ("High", true), Quality::Low);
    if (selectedId() != 3 || quality() != Quality::High || visualHz (60) != 60) return 7;
    select (preferenceId ("Medium", true), Quality::Low);
    if (selectedId() != 2 || quality() != Quality::Medium) return 8;
    select (preferenceId ("Low", true), Quality::High);
    if (selectedId() != 1 || quality() != Quality::Low) return 9;
    for (const auto q : {Quality::High, Quality::Medium, Quality::Low, Quality::Lite, Quality::High})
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
