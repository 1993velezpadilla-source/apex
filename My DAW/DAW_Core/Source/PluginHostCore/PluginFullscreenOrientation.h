#pragma once

namespace DAW
{
// UI-thread policy shared by all fullscreen plugin windows. Android changes
// orientation asynchronously: restore the displayed orientation first, then
// restore auto-rotation once that orientation has actually settled.
class PluginFullscreenOrientation
{
public:
    static constexpr int landscape = 4 | 8;
    static constexpr double settleMs = 100;
    static constexpr double timeoutMs = 2000;

    int acquire(int allowed, int current) noexcept
    {
        if (users++ != 0) return 0;
        // A plugin reopened before restoration completed still belongs to
        // the same original DAW orientation; never capture transient landscape.
        if (!restoring)
        {
            previousAllowed = allowed;
            previousCurrent = current;
        }
        restoring = false;
        settledAt = -1;
        return landscape;
    }

    int release(double nowMs) noexcept
    {
        if (users == 0 || --users != 0) return 0;
        restoring = true;
        deadline = nowMs + timeoutMs;
        settledAt = -1;
        return previousCurrent;
    }

    int poll(int current, double nowMs) noexcept
    {
        if (!restoring || users != 0) return 0;
        if (current == previousCurrent)
        {
            if (settledAt < 0) settledAt = nowMs;
        }
        else
            settledAt = -1;

        // Some system-managed displays can reject orientation requests.
        // Always return the old rotation policy rather than leaving a lock.
        if ((settledAt >= 0 && nowMs - settledAt >= settleMs) || nowMs >= deadline)
        {
            restoring = false;
            return previousAllowed;
        }
        return 0;
    }

    bool isRestoring() const noexcept { return restoring; }
    int activeUsers() const noexcept { return users; }

private:
    int users = 0, previousAllowed = 15, previousCurrent = 1;
    bool restoring = false;
    double deadline = 0, settledAt = -1;
};
}
