#pragma once
#include <algorithm>

namespace DAW
{
// Dimensions in logical pixels. During scrolling, width is the original
// channel width, even for the last channel partially occluded by Master.
struct VerticalMixerLayout
{
    static constexpr int channelWidth = 96, masterWidth = 136;
    int crown, title, switches, pan, extra, footer, laneTop, laneBottom;
    int meterWidth, meterX, railX, capWidth, capHeight, scaleX;

    VerticalMixerLayout(int width, int height, bool master)
    {
        // The 320px floating window and 276px dock both have less than
        // 300px left for a strip after title, frame and scrollbar insets.
        crown = height >= 200 ? std::min(height / 10, 54) : 0;
        title = std::clamp(height / 9, 19, 28) + crown;
        switches = std::clamp(height / 8, 17, 34);
        pan = std::clamp(height / 4, 28, 62);
        if (crown > 0 && height < 325)
            pan = 32 + std::max(0, height - 250) * 2 / 5;
        extra = height >= 245 ? std::clamp((height - 80) / 8, 20, 30) : 0;
        footer = std::clamp(height / 10, 17, 27);
        laneTop = title + switches + pan + extra + footer + 2;
        // The last 9% contains the bevel and the cable terminal at 97.9%.
        // Keep the fader, meter, and all dB markings above that metalwork.
        laneBottom = std::max(0, height - std::max(12, (height * 9 + 99) / 100));
        if (laneBottom - laneTop < 13)
        {
            const int compact = std::max(0, laneBottom - 15);
            title = switches = footer = compact / 5;
            pan = compact - title - switches - footer;
            laneTop = std::min(laneBottom, compact + 2);
        }
        meterWidth = master ? std::clamp(width / 6, 16, 34) : std::clamp(width / 8, 8, 19);
        meterX = width - meterWidth - 6;
        capHeight = std::clamp((laneBottom - laneTop) / 4, 12, master ? 52 : 44);
        capHeight = std::min(capHeight, std::max(0, laneBottom - laneTop - 1));
        capWidth = std::clamp((capHeight * 52 + 44) / 89, 16, std::max(16, (meterX - 8) / 2));
        railX = 6 + capWidth / 2 + std::max(0, meterX - capWidth - 44) / 2;
        scaleX = railX + (capWidth + 1) / 2 + 3;
    }

    int travel() const { return laneBottom - laneTop - capHeight; }
    float yForLevel(float norm) const { return laneTop + capHeight * 0.5f + (1.f - norm) * travel(); }
};
}
