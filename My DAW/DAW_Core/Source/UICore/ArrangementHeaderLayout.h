#pragma once
#include "MobilePanelGeometry.h"
#include <array>

namespace DAW::mobile
{
// All horizontal coordinates are relative to the visible viewport. Only the
// caller adds scroll offsets, once, after partitioning the interactive areas.
constexpr int historyKeyWidth = 42;
constexpr int historyStripWidth = 2 * historyKeyWidth;
struct ArrangementHeader
{
    int stripWidth{};
    PanelBounds eye{}, lock{}, shield{}, piano{}, history{};
};

constexpr ArrangementHeader arrangementHeader(int width, int height, bool upperHistory, bool piano) noexcept
{
    ArrangementHeader r{};
    if (width <= 0 || height <= 0) return r;
    int end = width;
    if (upperHistory)
    {
        end = maxInt(0, width - historyStripWidth);
        r.history = {end, 0, width-end, height};
    }
    if (piano && height >= 28 && end >= 180)
    {
        r.piano = {end-56, (height-28)/2, 48, 28};
        end -= 64;
    }
    else if (!upperHistory && end >= 720)
        end -= 64; // Keep the familiar wide desktop alignment.
    if (end >= 124)
    {
        const int h = minInt(40, height);
        const int y = (height-h)/2;
        r.eye = {end-80, y, 36, h};
        r.lock = {end-40, y, 36, h};
        r.shield = {r.eye.x, y, 76, h};
        end -= 84;
    }
    r.stripWidth = end;
    return r;
}

struct ArrangementStrip
{
    std::array<PanelBounds, 10> tools{};
    PanelBounds brush{}, more{}, add{}, playlist{}, arm{}, snap{}, metro{};
};

constexpr ArrangementStrip arrangementStrip(int width, int height, bool mobile) noexcept
{
    ArrangementStrip out{};
    if (width <= 0 || height <= 0) return out;
    // Keep the desktop shortcut only where all edit tools and the shortcut
    // have their own targets. On mobile TRACKS already owns Quick Track.
    const int h = minInt(height, 40);
    const int y = (height-h)/2;
    int end = width;
    if (!mobile && width >= 520)
    {
        out.add = {width-54, y, 44, h};
        end = out.add.x - 6;
    }

    // Never paint a fraction of the last tool. On a compact phone fit
    // ten 36..44 pt buttons, then use one overflow button if necessary.
    const int pad = end >= 456 ? 8 : 2;
    const int gap = end >= 456 ? 4 : 2;
    const int count = (int)out.tools.size();
    // Reserve More on desktop when the complete strip cannot fit.
    // Brush belongs to the selected track and is independent of editor modes.
    const int fullWidth = pad + (count+1) * (40+gap) + 6 + 86+64+90+64 + 3*7;
    const int spare = !mobile && end < fullWidth ? 44 : 0;
    const int available = maxInt(0, end - 2*pad);
    const bool showBrush = available + gap - spare >= (count+1) * (36+gap);
    const int fit = (available + gap) / (36 + gap);
    const int visible = fit >= count && available + gap - spare >= count * (36 + gap)
        ? count : minInt(count-1, maxInt(0, fit-1));
    const int buttonW = visible == count
        ? minInt(mobile ? 44 : 40, (available + gap - spare) / (count + (showBrush ? 1 : 0)) - gap)
        : minInt(44, (available + gap) / maxInt(1,fit) - gap);
    int x = pad;
    for (int i = 0; i < visible; ++i)
    {
        out.tools[(unsigned)i] = {x, y, buttonW, h};
        x += buttonW + gap;
        if (showBrush && i == 4) // immediately after Draw
        {
            out.brush = {x, y, buttonW, h};
            x += buttonW + gap;
        }
    }
    if (visible < count)
    {
        if (end >= 36)
        {
            if (x + 36 > end) x = 0;
            out.more = {x, y, minInt(44, end-x), h};
        }
        return out;
    }
    x += 6;
    // Mobile has its own Tools panel. Desktop exposes hidden settings in More.
    const bool more = !mobile && x + 86+64+90+64 + 3*7 > end;
    const int limit = end - (more ? 44 : 0);
    const auto place = [&](PanelBounds& slot, int w) constexpr
    {
        if (x + w <= limit)
        {
            slot = {x, y, w, h};
            x += w + 7;
        }
    };
    place(out.playlist, 86);
    place(out.arm, 64);
    place(out.snap, 90);
    place(out.metro, 64);
    if (more && x + 36 <= end) out.more = {x, y, minInt(40, end-x), h};
    return out;
}
}
