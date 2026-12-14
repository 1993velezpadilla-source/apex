#include "../../Source/PluginHostCore/PluginFullscreenOrientation.h"
#include <cstdlib>
#include <iostream>

namespace {
int checks = 0;
void require(bool condition, const char* message)
{
    ++checks;
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
}
int main()
{
    using Policy = DAW::PluginFullscreenOrientation;
    for (int allowed : {1, 2, 3, 4, 8, 12, 15})
        for (int current : {1, 2, 4, 8})
        {
            if (!(allowed & current)) continue;
            Policy p;
            require(p.acquire(allowed,current) == 12, "Fullscreen did not request landscape");
            require(p.acquire(12,4) == 0 && p.activeUsers() == 2, "Nested window changed original orientation");
            require(p.release(100) == 0, "Closing one of two windows restored too early");
            require(p.release(200) == current, "Last close must actively request the original displayed orientation");
            require(p.isRestoring(), "Restoration ended before Android rotated");
            const int other = current == 1 ? 4 : 1;
            require(p.poll(other,250) == 0 && p.poll(other,700) == 0,
                    "Auto-rotate restored before the requested rotation completed");
            require(p.poll(current,750) == 0, "Orientation was not allowed to settle");
            require(p.poll(current,849) == 0 && p.poll(current,850) == allowed,
                    "Previous rotation policy was not restored after the transition");
            require(!p.isRestoring() && p.poll(other,900) == 0 && p.release(950) == 0,
                    "Stale cleanup modified an inactive session");
        }
    // Reopen while the OS is still rotating back. Preserve the original portrait.
    Policy reopened;
    require(reopened.acquire(15,1) == 12 && reopened.release(10) == 1, "Initial portrait return failed");
    require(reopened.acquire(1,4) == 12, "Reopening did not cancel a pending restore");
    require(reopened.poll(1,500) == 0 && !reopened.isRestoring(), "Old restore overrode an active plugin");
    require(reopened.release(600) == 1, "Reopened window captured temporary landscape");
    require(reopened.poll(1,610) == 0 && reopened.poll(1,710) == 15, "Original auto-rotate policy lost");
    // A new session after restoration must take a fresh landscape snapshot.
    require(reopened.acquire(15,8) == 12 && reopened.release(1000) == 8, "Fresh session reused portrait state");
    require(reopened.poll(8,1010) == 0 && reopened.poll(8,1110) == 15, "Landscape did not remain landscape");
    // Unstable/ignored rotations must never permanently lock the DAW.
    Policy ignored;
    ignored.acquire(15,1); ignored.release(0);
    require(ignored.poll(4,1999) == 0 && ignored.poll(4,2000) == 15 && !ignored.isRestoring(),
            "Ignored platform request left a permanent rotation lock");
    Policy unstable;
    unstable.acquire(15,1); unstable.release(0);
    require(unstable.poll(1,100) == 0 && unstable.poll(4,150) == 0
        && unstable.poll(1,175) == 0 && unstable.poll(1,250) == 0 && unstable.poll(1,275) == 15,
        "An unstable rotation restored the sensor policy prematurely");
    std::cout << "Plugin orientation return: " << checks << " checks; PASS\n";
}
