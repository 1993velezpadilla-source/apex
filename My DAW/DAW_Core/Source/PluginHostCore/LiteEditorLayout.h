#pragma once
#include <algorithm>

namespace DAW::editorfit
{
struct LiteSize { int w, h; };

// Opto exposes two different faceplates. Its initial requested size refers
// to the display at construction time, which can change while it is open.
constexpr LiteSize liteOptoFace(int width, int height) noexcept
{
    return height > width ? LiteSize{320, 550} : LiteSize{1040, 280};
}

// Use the same sizing policy on first open and every workspace change.
// Never feed a previous device's clamped size into the next orientation.
constexpr LiteSize liteWindow(int width, int height, int requestedW, int requestedH) noexcept
{
    if (width <= 0 || height <= 0) return {};
    return {std::min(width, std::max(320, std::min(requestedW, width * 9 / 10))),
            std::min(height, std::max(300, std::min(requestedH, height * 9 / 10)))};
}

// Space for caption, value and rotary hit area even on short phones. The
// existing editor transform scales both the painting and the pointer input.
constexpr LiteSize liteCanvas(int width, int height) noexcept
{
    if (width <= 0 || height <= 0) return {};
    const bool wide = width >= 600 || (width * 2 >= height * 3 && height < 470);
    const int minW = wide ? 610 : 320;
    const int minH = wide ? 320 : 560;
    if (width >= minW && height >= minH) return {width, height};
    // Keep the viewport's aspect ratio unless that would cross the compact
    // breakpoint in a square editor. Never reduce the requested resolution.
    const int w = std::max({width, minW, width * minH / height});
    const int h = std::max({height, minH, height * minW / width});
    // Bound transient aspect ratios during a resize, e.g. a 1 px high
    // content area while a host is attaching or being minimized.
    return {wide ? std::min(std::max(width, 1100), w) : std::min(599, w),
            std::min(std::max(height, 900), h)};
}
}
