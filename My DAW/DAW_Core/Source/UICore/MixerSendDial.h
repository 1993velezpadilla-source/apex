#pragma once
#include <algorithm>
#include <cmath>

namespace DAW::MixerSendDial
{
// Angles in MixerRoutingArt, Bubblegum and the graph all use linear gain.
inline float gainAfterDrag(float start, float up) noexcept
{
    return std::clamp(start + .005f * up, 0.f, 2.f);
}

inline float decibels(float gain) noexcept
{
    return gain > 0.f ? 20.f * std::log10(gain) : -INFINITY;
}

// Allocate right to left, starting at the pinned Master. The caller has
// already removed the active edge navigation buttons from this area.
struct Lane
{
    float left, right, top, height;
    static constexpr float touch = 20.f;
    struct Position { float x, y, radius; };

    Position place(float x, float y) noexcept
    {
        if (height < 34.f || right - left < touch * 2.f + 2.f)
            return {x,y,0.f};
        const float centre = std::clamp(x, left + touch + 1.f, right - touch - 1.f);
        // Keep the tip for an exceptionally crowded strip rather than move
        // its knob over another channel and imply a different destination.
        if (std::abs(centre-x) > 58.f) return {x,y,0.f};
        right = centre - touch - 1.f;
        const float r = std::clamp(height * .30f, 12.f, 16.f);
        return {centre, top + std::min(height * .5f, r + 5.f), r};
    }
};
}
