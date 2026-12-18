#pragma once
#include <algorithm>
namespace DAW::editorfit
{
// Widths in JUCE logical units. Always allocate the drag handle first.
// Optional actions move to the host menu rather than squeezing hit targets.
struct HeaderLayout
{
    static constexpr int minGrip = 72, height = 42;
    explicit HeaderLayout(int width, bool hasBank)
    {
        const int w = std::max(0, width);
        const int reserved = std::min(w, minGrip);
        const int available = w - reserved;
        icon = std::min(38, available / 5);
        mix = std::min(56, (available - 3 * icon) / 2 + std::min(4, available / 10));
        bypass = std::min(50, available - 3 * icon - mix);
        int spare = available - 3 * icon - mix - bypass;
        if (hasBank && spare >= 56) { presets = 56; spare -= presets; }
        if (spare >= 38) { minimise = 38; spare -= minimise; }
        if (spare >= 52) { mode = 52; spare -= mode; }
        grip = reserved + spare;
        overflow = (hasBank && !presets) || !mode || !minimise;
    }
    int grip = 0, presets = 0, mix = 0, bypass = 0, mode = 0, minimise = 0, icon = 0;
    bool overflow = false;
};

inline float scaleFor(int availableW,int availableH,int nativeW,int nativeH)
{
    if(availableW<=0||availableH<=0||nativeW<=0||nativeH<=0)return 1.0f;
    return std::clamp(std::min((float)availableW/nativeW,(float)availableH/nativeH),0.1f,4.0f);
}
}
