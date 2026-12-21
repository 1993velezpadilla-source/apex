#pragma once

#include <algorithm>

namespace DAW
{
// Local coordinates on the APEX vertical chassis, measured from its top left.
// A strip partially obscured by the pinned Master still has its full artwork width.
struct MixerCableGeometry
{
    struct Point { float x, y; };

    static constexpr Point tip(float fullWidth, float height) noexcept
    {
        return { fullWidth * 0.5f, height * 0.979f };
    }

    // Origin and destination get different sockets even when both are beyond
    // the same edge. Both renderers and the navigation hit areas use these
    // centres, in host coordinates, including after drag or split resize.
    static constexpr Point offscreenAnchor(float left, float right, float laneCentreY,
                                           int side, bool source) noexcept
    {
        const float width = std::max(0.0f, right - left);
        const float offset = source ? std::min(width * 0.375f, 70.0f)
                                    : std::min(width * 0.125f, 22.0f);
        return { side < 0 ? left + offset : right - offset, laneCentreY };
    }

    // Only offscreen tips go to the external routing lane. Never push a
    // visible connector inwards, even when just one pixel remains in view.
    static constexpr Point endpoint(Point projected, float left, float right, float laneY) noexcept
    {
        const auto inset = std::clamp((right - left) * 0.5f, 0.0f, 24.0f);
        if (projected.x < left) return { left + inset, laneY };
        if (projected.x >= right) return { right - inset, laneY };
        return projected;
    }
};
}
