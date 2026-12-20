#pragma once
#include <algorithm>
#include <cmath>

namespace DAW
{
// Logical coordinates from a fixed reference point, not the child scrolling
// underneath the finger. Lock the initial direction until lift or cancel.
struct TouchIntent
{
    enum class Phase { idle, pending, horizontal, vertical, cancelled };
    Phase phase = Phase::idle;
    int owner = -1;

    bool owns(int id) const noexcept { return owner == id && phase != Phase::idle; }
    bool begin(int id) noexcept
    {
        if (phase != Phase::idle && owner != id)
        {
            phase = Phase::cancelled;
            return false;
        }
        owner = id;
        phase = Phase::pending;
        return true;
    }
    void cancel() noexcept { if (phase != Phase::idle) phase = Phase::cancelled; }
    void clear() noexcept { *this = {}; }

    Phase direction(int id, float dx, float dy) noexcept
    {
        if (!owns(id)) return Phase::cancelled;
        if (phase != Phase::pending) return phase;
        const float x = std::abs(dx), y = std::abs(dy);
        if (std::max(x,y) >= 7.f)
        {
            if (x >= y * 1.25f) phase = Phase::horizontal;
            else if (y >= x * 1.25f) phase = Phase::vertical;
            else if (std::max(x,y) >= 11.f) phase = Phase::cancelled;
        }
        return phase;
    }

    void travel(int id, float dx, float dy) noexcept
    {
        if (owns(id) && dx*dx + dy*dy > 81.f) cancel();
    }
    bool tap(int id, float dx, float dy) noexcept
    {
        if (!owns(id)) return false;
        travel(id, dx, dy);
        const auto accept = phase == Phase::pending;
        clear();
        return accept;
    }
};
}
