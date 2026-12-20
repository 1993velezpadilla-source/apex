#include "../../Source/UICore/MixerHardwareRow.h"
#include "../../Source/UICore/VerticalMixerLayout.h"
#include <cassert>
#include <initializer_list>

int main()
{
    using namespace DAW;
    for (const int w : {160, 319, 320, 360, 390, 430, 768, 1080})
        for (const int h : {48, 64, 80, 96, 130, 360})
        {
            const auto row = mobile::hardwareRow(w, h);
            assert(row.fitted == (w >= 320 && h >= 64));
            if (!row.fitted) continue;
            assert(row.eye.x + row.eye.width <= row.name.x);
            assert(row.name.y + row.name.height <= row.pan.y);
            assert(row.name.x + row.name.width <= row.value.x);
            assert(row.value.x + row.value.width <= row.mute.x);
            assert(row.clip.x == row.value.x && row.clip.width == row.value.width);
            assert(row.clip.height >= 24 && row.clip.y + row.clip.height <= row.meter.y);
            assert(row.clip.y <= row.value.y && row.clip.y + row.clip.height >= row.value.y + row.value.height);
            assert(row.mute.x + row.mute.width == row.solo.x);
            assert(row.solo.x + row.solo.width == row.arm.x);
            assert(row.arm.x + row.arm.width == row.menu.x);
            assert(row.menu.x + row.menu.width < w);
            assert(row.pan.x + row.pan.width < row.meter.x);
            assert(row.arm.y + row.arm.height <= row.meter.y);
            assert(row.meter.y + row.meter.height <= row.meterTicks.y);
            assert(row.meterTicks.y + row.meterTicks.height <= row.fader.y);
            assert(row.fader.x == row.meter.x && row.fader.width == row.meter.width);
            assert(row.fader.y + row.fader.height <= h);
        }

    for (const bool master : {false, true})
        for (const int w : {80, 96, 136, 160})
            for (int h = 64; h <= 1600; ++h)
            {
                const VerticalMixerLayout strip(w, h, master);
                assert(strip.laneBottom * 100 <= 91 * h);
                assert(strip.travel() > 0);
                if (h >= 200 && h < 300)
                {
                    assert(strip.crown >= 20);
                    assert(strip.title - strip.crown >= 19);
                    assert(strip.pan >= 32);
                    assert(strip.travel() >= 40);
                }
                assert(strip.yForLevel(0.f) + strip.capHeight * .5f == strip.laneBottom);
                assert(strip.yForLevel(1.f) - strip.capHeight * .5f == strip.laneTop);
                assert(strip.scaleX < strip.meterX);
                assert(strip.meterX + strip.meterWidth < w);
            }
}
