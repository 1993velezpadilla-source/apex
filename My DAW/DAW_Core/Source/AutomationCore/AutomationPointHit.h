#pragma once

#include <algorithm>
#include <cstdint>

// Hit geometry is in logical component coordinates, so OS scaling and device
// orientation never change which node is closest to the pointer.
namespace DAW
{
struct AutomationPointHit
{
    AutomationPointHit(float x, float y, bool finger) noexcept
        : pointerX(x), pointerY(y), bestSquared(finger ? 20.f * 20.f : 8.f * 8.f) {}

    void consider(int index, float x, float y) noexcept
    {
        const float dx = x - pointerX, dy = y - pointerY;
        const float squared = dx * dx + dy * dy;
        if (squared < bestSquared || (nearest < 0 && squared == bestSquared))
        {
            nearest = index;
            bestSquared = squared;
        }
    }

    int nearest = -1;

private:
    float pointerX, pointerY, bestSquared;
};

// Restrict a move to the visible edit range and the open interval between
// adjacent nodes. setPoint() normally replaces a node at a colliding time.
template <typename Points>
std::int64_t automationDragTime(const Points& points, int index, std::int64_t requested,
                                std::int64_t first, std::int64_t last) noexcept
{
    if (index > 0)
        first = std::max<std::int64_t>(first, points[index - 1].timeSamples + 1);
    if (index + 1 < static_cast<int>(points.size()))
        last = std::min<std::int64_t>(last, points[index + 1].timeSamples - 1);
    return std::clamp(requested, first, last);
}
}
