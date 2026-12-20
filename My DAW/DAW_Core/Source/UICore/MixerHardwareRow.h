#pragma once
#include "MobilePanelGeometry.h"
#include <algorithm>

namespace DAW::mobile
{
// All values are in the host's logical coordinates. The row owns hit targets,
// while the renderer fits the knob, caps and highlights within those targets.
struct HardwareRow : QuickMixRow
{
    PanelBounds arm{}, eye{};
    bool fitted = false;
};

constexpr HardwareRow hardwareRow(int w, int h, bool master = false) noexcept
{
    HardwareRow r{};
    if (w < 160 || h < 24) return r;
    r.fitted = true;
    const auto box = [](int l, int t, int right, int bottom)
    {
        return PanelBounds{l, t, std::max(0, right-l), std::max(0, bottom-t)};
    };
    const int edge = std::clamp(w / 18, 8, 34);
    const int end = w-edge;
    const bool slim = h < 50;
    const bool narrow = w < 260;
    const int key = std::clamp((w*74+500)/1000, narrow ? 16 : 21, 48);
    const int keysX = end - (master ? 3 : 4)*key;
    const int titleH = slim ? h/2 : std::min(h*45/100, std::clamp((h*36+50)/100, 24, 64));
    const int inset = slim ? 0 : std::max(1, titleH/10);
    r.menu = box(end-key, inset, end, titleH);
    if (!master) r.arm = box(end-2*key, inset, end-key, titleH);
    r.mute = box(keysX, inset, keysX+key, titleH);
    r.solo = box(keysX+key, inset, keysX+2*key, titleH);

    const int dbW = std::min(keysX-edge-36, std::clamp(w*19/100, 43, 120));
    const int dbX = std::min(w*45/100, keysX-dbW-(narrow ? 2 : 5));
    r.clip = box(dbX, 0, dbX+dbW, titleH);
    const int glassH = std::min(std::min(titleH-2, dbW*39/100), std::clamp(titleH*64/100, 14, 34));
    const int glassY = (titleH-glassH+inset)/2;
    r.value = box(dbX, glassY, dbX+dbW, glassY+glassH);
    const int logoW = w < 236 || h < 36 ? 0 : std::min(w*12/100, titleH*3/2);
    const int nameX = edge + (logoW ? logoW+std::max(5,w/42) : 1);
    r.eye = box(edge+1, inset, edge+logoW+1, titleH);
    r.name = box(nameX, inset, dbX-2, titleH);

    const int railStart = std::clamp(w*35/100, 48, 230);
    const int railEnd = w-std::clamp(w*76/1000, 14, 52);
    const int usable = h-titleH;
    const int pad = std::clamp(usable/10, 1, 12);
    const int bottom = h-pad;
    const int capH = std::clamp(usable*36/100, 6, 54);
    const int capY = bottom-capH;
    const int meterH = std::min(std::max(4, usable*25/100), 36);
    const int meterY = titleH+std::max(0, (capY-titleH-meterH)*2/9);
    r.fader = box(railStart, capY, railEnd, bottom);
    r.meter = box(railStart, meterY, railEnd, meterY+meterH);
    r.meterTicks = box(railStart, meterY+meterH, railEnd, capY);
    const int cx = (railStart+edge/4)/2;
    const int radius = std::min(railStart/3, 72);
    const int labelH = usable >= 40 ? std::clamp(usable*19/100, 9, 20) : 0;
    const int knobH = std::min(bottom-titleH-labelH, radius*2);
    const int knobY = titleH+std::max(0,(bottom-titleH-knobH-labelH)/2);
    r.pan = box(cx-radius, knobY, cx+radius, knobY+knobH);
    r.panLabel = box(cx-radius, knobY+knobH, cx+radius, knobY+knobH+labelH);
    return r;
}
}
