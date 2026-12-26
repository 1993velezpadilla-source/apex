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

    // Keep the send at the chassis tip. Fit SC and Wet vertically when
    // possible. With a short footer share the second row, including before
    // the send exists, so neither button moves after the first tap.
    struct Terminals { Point sc, wet; };
    static constexpr Terminals terminals(Point tip, float bottom) noexcept
    {
        if (bottom - tip.y >= 84.f)
            return { {tip.x,tip.y+31.f}, {tip.x,tip.y+65.f} };
        const auto y = std::min(bottom-14.f, tip.y+33.f);
        return { {tip.x-14.f,y}, {tip.x+16.f,y} };
    }

    // Shared by the overlay, navigation hit tests and popup anchoring.
    // At a screen edge the tab slides in just enough to remain usable.
    struct Box
    {
        float x,y,w,h;
        constexpr Point centre() const noexcept { return {x+w*.5f,y+h*.5f}; }
    };

    static constexpr Box sideTab(float left, float right, float bottom, float hostWidth,
                                 int side, bool source, bool hasDestinationOnSide) noexcept
    {
        if (!side || hostWidth <= 0 || bottom <= 0 || right <= left) return {};
        const float gap = side < 0 ? left : hostWidth - right;
        const float width = std::min(hostWidth * .5f, std::clamp(gap,28.f,40.f));
        const float height = std::min(38.f, std::max(0.f,(bottom-2.f)*.5f));
        const float x = std::clamp(side < 0 ? left-width : right, 0.f, hostWidth-width);
        const float y = bottom-height-(source && hasDestinationOnSide ? height+2.f : 0.f);
        return {x,std::max(0.f,y),width,height};
    }

    // One visual trunk per direction and kind. Never modify the actual
    // connections. A live route takes precedence over a muted representative.
    struct Bundle
    {
        int left = -1, right = -1;
        constexpr int& slot(int side) noexcept { return side < 0 ? left : right; }
        static constexpr bool outsideTogether(int origin, int target) noexcept
        {
            return origin != 0 && origin == target;
        }
    };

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
