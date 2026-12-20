#pragma once
#include <algorithm>

namespace DAW
{
// Geometry is derived from the full strip, never its visible viewport slice.
// The tool menu holds trim, polarity, automation, send taps and Track Lens.
struct VerticalMixerLayout
{
    static constexpr int channelWidth = 96, masterWidth = 136;
    int crown, title, switches, pan, footer, laneTop, laneBottom;
    int meterWidth, meterX, railX, capWidth, capHeight, scaleX;
    int margin;

    VerticalMixerLayout(int width, int height, bool /*master*/, int bankWidth = 0)
    {
        const int w = std::max(48,width), h = std::max(0,height);
        // Use a common height budget for all strips in a bank, including
        // the wider pinned Master and the indented children of a folder.
        const int u = bankWidth > 0 ? std::max(48, bankWidth) : w;
        const int foot = std::min(h, std::max(12,(h*11+99)/100));
        laneBottom = h - foot;
        crown = h < 128 ? 0 : std::min(u*58/100, h*13/100);
        const int name = std::clamp(h*6/100, 19, std::clamp(u/5, 20, 36));
        title = crown + name;
        switches = std::clamp(std::min(u*24/100,h/10), 18, 48);
        pan = std::clamp(std::min(u*40/100,h*14/100),32,80);
        footer = std::clamp(std::min(u*24/100,h*9/100),18,46);
        const int chrome = title + switches + pan + footer;
        const int budget = std::max(0, laneBottom-std::clamp(h/4,14,60)-2);
        if (chrome > budget)
        {
            title = title*budget/chrome;
            crown = crown*budget/chrome;
            switches = switches*budget/chrome;
            footer = footer*budget/chrome;
            pan = budget - title - switches - footer;
        }
        laneTop = std::min(laneBottom,title + switches + pan + footer + 2);
        margin = std::max(4,w*8/100);
        // Left to right: scale, fader, independent L/R window. Share one
        // travel mapping with automation and hit tests, even at the stops.
        railX = (w*39+50)/100;
        meterX = (w*58+50)/100;
        meterWidth = std::max(10,w*27/100);
        scaleX = std::max(3,w*7/100);
        const int length = laneBottom-laneTop;
        const int maxCap = std::clamp(u*42/100, 26, 91);
        capHeight = std::min(std::max(0,length-1),std::clamp(length*30/100, 12, maxCap));
        capWidth = std::min(std::max(8,w*22/100),std::max(7,capHeight*61/100));
    }

    int travel() const { return laneBottom - laneTop - capHeight; }
    float travelInset() const { return capHeight * .5f; }
    float yForLevel(float norm) const { return laneTop + travelInset() + (1.f - norm) * travel(); }
};
}
