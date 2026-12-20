#pragma once
#include "MobilePanelGeometry.h"

namespace DAW::mobile
{
// The hardware design uses a 1000 x 232 face. Round shared boundaries once,
// so two neighbouring buttons can never own the same pointer position.
struct HardwareRow : QuickMixRow
{
    PanelBounds arm{}, eye{};
    bool fitted = false;
};

constexpr HardwareRow hardwareRow(int w, int h) noexcept
{
    HardwareRow r{quickMixRow(w, h)};
    if (w < 320 || h < QuickMixRow::minimumHeight)
        return r;

    const auto x = [w](int v) { return int((static_cast<long long>(v) * w + 500) / 1000); };
    const auto y = [h](int v) { return int((static_cast<long long>(v) * h + 116) / 232); };
    const auto box = [&](int l, int t, int right, int bottom)
    {
        return PanelBounds{x(l), y(t), x(right) - x(l), y(bottom) - y(t)};
    };
    r.fitted = true;
    r.eye = box(65, 19, 184, 82);
    r.name = box(195, 10, 438, 86);
    r.value = box(449, 23, 650, 78);
    r.clip = box(449, 5, 650, 95); // full reset target over the dB display, clear of ARM and the meter
    r.mute = box(660, 5, 732, 95);
    r.solo = box(732, 5, 804, 95);
    r.arm  = box(804, 5, 875, 95);
    r.menu = box(875, 5, 947, 95);
    r.pan = box(81, 86, 251, 201);
    r.panLabel = box(86, 201, 246, 228);
    r.meter = box(346, 100, 914, 133);
    r.meterTicks = box(334, 135, 929, 161);
    r.fader = box(346, 162, 914, 208);
    return r;
}
}
