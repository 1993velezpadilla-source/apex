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
