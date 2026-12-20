#pragma once
#include <algorithm>

namespace DAW
{
// Dimensions in logical pixels. During scrolling, width is the original
// channel width, even for the last channel partially occluded by Master.
struct VerticalMixerLayout
{
    static constexpr int channelWidth = 96, masterWidth = 136;
    int title, switches, pan, extra, footer, laneTop, laneBottom;
    int meterWidth, meterX, railX, capWidth, capHeight, scaleX;

    VerticalMixerLayout(int width, int height, bool master)
    {
        title = std::clamp(height / 9, 19, 28);
        switches = std::clamp(height / 8, 17, 34);
        pan = std::clamp(height / 4, 28, 62);
        extra = height >= 245 ? std::clamp((height - 80) / 8, 20, 30) : 0;
        footer = std::clamp(height / 10, 17, 27);
        laneTop = title + switches + pan + extra + footer + 2;
        laneBottom = height - 5;
        meterWidth = master ? std::clamp(width / 6, 16, 34) : std::clamp(width / 8, 8, 19);
        meterX = width - meterWidth - 6;
        capWidth = std::clamp((meterX - 8) / 2, 20, master ? 56 : 42);
        capHeight = std::clamp((laneBottom - laneTop) / 4, 12, master ? 24 : 20);
        railX = 6 + capWidth / 2 + std::max(0, meterX - capWidth - 44) / 2;
        scaleX = railX + (capWidth + 1) / 2 + 3;
    }

    int travel() const { return laneBottom - laneTop - capHeight; }
    float yForLevel(float norm) const { return laneTop + capHeight * 0.5f + (1.f - norm) * travel(); }
};
}
