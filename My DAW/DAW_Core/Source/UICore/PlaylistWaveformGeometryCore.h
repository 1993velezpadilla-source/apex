#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace DAW
{
// Project time selects a window in the immutable decoded source. Stretch
// changes the displayed duration once; pitch never changes that duration.
struct PlaylistWaveformGeometryCore final
{
    struct Window { double first=0, last=0; bool valid=false; };
    static Window sourceWindow(double firstFraction, double lastFraction,
        int64_t firstSample, int64_t lastSample, bool reversed) noexcept
    {
        if (!std::isfinite(firstFraction) || !std::isfinite(lastFraction)
            || firstSample<0 || lastSample<=firstSample || lastFraction<=firstFraction)
            return {};
        const double a=std::clamp(firstFraction,0.0,1.0);
        const double b=std::clamp(lastFraction,0.0,1.0);
        if (b<=a) return {};
        const double length=static_cast<double>(lastSample-firstSample);
        return reversed
            ? Window{lastSample-b*length,lastSample-a*length,true}
            : Window{firstSample+a*length,firstSample+b*length,true};
    }
    static float fadeGain(double projectOffset, int64_t length,
        int64_t fadeIn, int64_t fadeOut) noexcept
    {
        if (!std::isfinite(projectOffset) || length<=0) return 0;
        const double t=std::clamp(projectOffset,0.0,static_cast<double>(length));
        double gain=1;
        if (fadeIn>0) gain*=std::clamp(t/static_cast<double>(fadeIn),0.0,1.0);
        if (fadeOut>0) gain*=std::clamp((length-t)/static_cast<double>(fadeOut),0.0,1.0);
        return static_cast<float>(gain);
    }
};
}
