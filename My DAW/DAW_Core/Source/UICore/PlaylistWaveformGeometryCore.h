#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include "../SoundEngineCore/ApexClipGainFadeCore.h"

namespace DAW
{
// Project time selects a window in the immutable decoded source. Stretch
// changes the displayed duration once; pitch never changes that duration.
struct PlaylistWaveformGeometryCore final
{
    struct Window { double first=0, last=0; bool valid=false; };
    static Window sourceWindow(double firstFraction, double lastFraction,
        double firstSample, double lastSample, bool reversed) noexcept
    {
        if (!std::isfinite(firstFraction) || !std::isfinite(lastFraction)
            || !std::isfinite(firstSample) || !std::isfinite(lastSample)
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
        int64_t fadeIn, int64_t fadeOut, int inCurve=0, int outCurve=0) noexcept
    {
        if (!std::isfinite(projectOffset) || length<=0) return 0;
        const double t=std::clamp(projectOffset,0.0,static_cast<double>(length));
        double gain=1;
        if (fadeIn>0) gain*=SoundEngine::ApexClipGainFadeCore::curve(
            static_cast<float>(t/static_cast<double>(fadeIn)),inCurve);
        if (fadeOut>0) gain*=SoundEngine::ApexClipGainFadeCore::curve(
            static_cast<float>(1.0-(t-std::max<int64_t>(0,length-fadeOut))/static_cast<double>(fadeOut)),outCurve);
        return static_cast<float>(gain);
    }
};
}
