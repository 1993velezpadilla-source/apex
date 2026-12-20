// Standalone, no JUCE or display required. Keep checks enabled with NDEBUG.
#include "../../Source/UICore/MixerCableGeometry.h"
#include "../../Source/UICore/MixerHardwareRow.h"
#include "../../Source/UICore/VerticalMixerLayout.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <iterator>

namespace
{
using DAW::mobile::PanelBounds;
using DAW::mobile::hardwareRow;
using DAW::VerticalMixerLayout;

constexpr int right(PanelBounds b) { return b.x + b.width; }
constexpr int bottom(PanelBounds b) { return b.y + b.height; }
constexpr bool present(PanelBounds b) { return b.width > 0 && b.height > 0; }
constexpr bool intersects(PanelBounds a, PanelBounds b)
{
    return present(a) && present(b) && a.x < right(b) && b.x < right(a)
        && a.y < bottom(b) && b.y < bottom(a);
}

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "%s:%d %dx%d %s: %s\n", __func__, __LINE__, w, h, \
                 master ? "master" : "track", #condition); \
    std::exit(EXIT_FAILURE); } } while (false)

void checkRow(int w, int h, bool master)
{
    const auto r = hardwareRow(w, h, master);
    CHECK(r.fitted == (w >= 160 && h >= 24));
    if (!r.fitted)
    {
        for (auto b : {r.name, r.clip, r.mute, r.solo, r.arm, r.menu, r.pan, r.meter, r.fader})
            CHECK(!present(b));
        return;
    }

    // The readout is intentionally inside the clip reset target. All other
    // controls and their labels must be disjoint, including at odd sizes.
    const PanelBounds boxes[] = {r.name, r.clip, r.mute, r.solo, r.menu, r.pan, r.meter,
                                 r.fader, r.meterTicks, r.arm, r.eye, r.panLabel};
    for (std::size_t i = 0; i < std::size(boxes); ++i)
    {
        const auto& b = boxes[i];
        CHECK(b.x >= 0 && b.y >= 0 && b.width >= 0 && b.height >= 0);
        CHECK(right(b) <= w && bottom(b) <= h);
        for (std::size_t j = 0; j < i; ++j)
            CHECK(!intersects(b, boxes[j]));
    }
    for (auto b : {r.name, r.clip, r.value, r.mute, r.solo, r.menu, r.pan, r.meter, r.fader})
        CHECK(present(b));
    CHECK(present(r.eye) == (w >= 236 && h >= 36));
    CHECK(right(r.eye) <= r.name.x && right(r.name) <= r.clip.x);
    CHECK(r.value.x == r.clip.x && r.value.width == r.clip.width);
    CHECK(r.value.y >= r.clip.y && bottom(r.value) <= bottom(r.clip));
    CHECK(r.clip.height >= (h >= 64 ? 24 : 12) && right(r.clip) <= r.mute.x);
    CHECK(bottom(r.clip) <= r.meter.y && bottom(r.clip) <= r.pan.y);

    // M S ARM ... on tracks. M S ... on Master, with no phantom ARM slot.
    CHECK(present(r.arm) == !master);
    CHECK(right(r.mute) == r.solo.x);
    CHECK(right(r.solo) == (master ? r.menu.x : r.arm.x));
    if (!master) CHECK(right(r.arm) == r.menu.x);
    for (auto key : {r.solo, r.arm, r.menu})
        if (present(key))
            CHECK(key.width == r.mute.width && key.y == r.mute.y && key.height == r.mute.height);
    CHECK(right(r.menu) < w && bottom(r.menu) <= r.meter.y);
    CHECK(bottom(r.pan) <= r.panLabel.y);
    if (h >= 64) CHECK(present(r.panLabel) && r.meterTicks.height >= 7);
    CHECK(bottom(r.meter) <= r.meterTicks.y && bottom(r.meterTicks) <= r.fader.y);
    CHECK(r.meter.x == r.meterTicks.x && r.meter.width == r.meterTicks.width);
    CHECK(r.fader.x == r.meter.x && r.fader.width == r.meter.width);
    CHECK(r.meter.height >= 4 && r.fader.height >= 6);

    // The rail spans centre positions. Leave space at both end stops for
    // the metal head (at most 54 wide or 11.3 percent of the rail).
    const float half = std::min(27.f, r.fader.width * .0565f);
    CHECK(r.fader.x - half > right(r.pan) && right(r.fader) + half <= w);

    // Portrait pinch zoom must leave the horizontal travel and keys in place.
    const auto normal = hardwareRow(w, 96, master);
    CHECK(r.fader.x == normal.fader.x && r.fader.width == normal.fader.width);
    CHECK(r.mute.x == normal.mute.x && right(r.menu) == right(normal.menu));
    CHECK(r.pan.x == normal.pan.x && r.pan.width == normal.pan.width);
}

void checkColumn(int w, int h, bool master)
{
    const VerticalMixerLayout l(w, h, master);
    CHECK(l.crown >= 0 && l.title > l.crown);
    CHECK(l.switches > 0 && l.pan > 0 && l.footer > 0);
    CHECK(l.laneTop == l.title + l.switches + l.pan + l.footer + 2);
    CHECK(l.laneBottom > l.laneTop && l.laneBottom < h);
    CHECK(l.laneBottom * 100 <= 89 * h);
    CHECK(l.laneBottom < DAW::MixerCableGeometry::tip(float(w), float(h)).y);
    CHECK(l.margin > 0 && w - 2*l.margin >= (master ? 3 : 4) * 10);
    if (h >= 128) CHECK(l.crown > 0);
    if (h >= 200)
    {
        CHECK(l.title - l.crown >= 19 && l.pan >= 32);
        CHECK(l.travel() >= 40);
    }

    // Labels on the left, then the entire movable cap, then the L/R window.
    const float halfWidth = .5f * l.capWidth, halfHeight = .5f * l.capHeight;
    CHECK(l.capWidth > 0 && l.capHeight > l.capWidth && l.travel() > 0);
    CHECK(l.scaleX > 0 && l.scaleX + 2 < l.railX - halfWidth);
    CHECK(l.railX + halfWidth + 2 <= l.meterX);
    CHECK(l.meterWidth >= 10 && l.meterX + l.meterWidth <= w - l.margin);
    CHECK(l.yForLevel(0.f) + halfHeight == l.laneBottom);
    CHECK(l.yForLevel(1.f) - halfHeight == l.laneTop);
    for (int step = 1; step <= 16; ++step)
    {
        const float y = l.yForLevel(step / 16.f);
        CHECK(y < l.yForLevel((step - 1) / 16.f));
        CHECK(y - halfHeight >= l.laneTop && y + halfHeight <= l.laneBottom);
    }

    // Master is wider but every gain reference must share the same baseline.
    const VerticalMixerLayout pinned(VerticalMixerLayout::masterWidth, h, true, w);
    CHECK(pinned.laneTop == l.laneTop && pinned.laneBottom == l.laneBottom);
    CHECK(pinned.yForLevel(.88f) == l.yForLevel(.88f));

    const VerticalMixerLayout expanded(w, h * 2, master);
    CHECK(expanded.travel() > l.travel());
    CHECK(expanded.railX == l.railX && expanded.meterX == l.meterX);
}
#undef CHECK
}

int main()
{
    unsigned rows = 0, columns = 0;
    for (bool master : {false, true})
    {
        // Sweep phone widths at every compact height, then test tablet and
        // split-screen rows through the full zoom range and beyond.
        for (int w = 159; w <= 450; ++w)
            for (int h = 23; h <= 180; ++h)
            {
                checkRow(w, h, master);
                ++rows;
            }
        for (int w : {0, 160, 259, 260, 319, 320, 396, 512, 648, 768, 793, 1080, 1280, 1920})
            for (int h = 0; h <= 720; ++h)
            {
                checkRow(w, h, master);
                ++rows;
            }

        // Vertical strips have a distinct minimum height in MixerStrip::resized.
        for (int w : {48, 49, 64, 73, 80, 95, VerticalMixerLayout::channelWidth, 97,
                      111, 135, VerticalMixerLayout::masterWidth, 137, 160, 224, 320})
            for (int h = 50; h <= 1600; ++h)
            {
                checkColumn(w, h, master);
                ++columns;
            }
    }
    std::printf("Mixer geometry passed: %u rows, %u vertical strips.\n", rows, columns);
}
