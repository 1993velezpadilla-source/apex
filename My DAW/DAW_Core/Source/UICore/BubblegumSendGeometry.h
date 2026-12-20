#pragma once

namespace DAW::BubblegumGlass
{
// All coordinates are relative to the row, excluding any scrollbar.
// Use the same centres for labels, paint and input on every platform.
struct Columns
{
    float sc, knob, erase, hitHalf;
};

constexpr Columns columns(float width) noexcept
{
    if (!(width > 0.f)) return {};
    const float scale = width < 220.f ? width / 220.f : 1.f;
    const float extra = width <= 270.f ? 0.f : width >= 300.f ? 5.f : (width - 270.f) / 6.f;
    const float spacing = 49.f * scale + extra;
    const float erase = width - 24.f * scale;
    return { erase - 2.f * spacing, erase - spacing, erase, 22.f * scale };
}

// JUCE measures clockwise from twelve o'clock. Use this endpoint for
// both the illuminated arc and the indicator, including during bypass.
inline constexpr float startAngle = -2.356194490192345f; // -135 degrees

constexpr float angleForGain(float level) noexcept
{
    if (!(level > 0.f)) return startAngle;
    if (level >= 2.f) return -startAngle;
    return (1.f - level) * startAngle;
}
} // namespace DAW::BubblegumGlass
