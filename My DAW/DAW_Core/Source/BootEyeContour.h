#pragma once
#include <algorithm>
namespace DAW {
inline float bootEyeOpening(float elapsedSeconds) noexcept
{
    const auto t = std::clamp(elapsedSeconds / 0.43f, 0.f, 1.f);
    return 0.15f + 0.85f * t * (2.f - t);
}
template<class Cubic>
inline void upperBootLid(float open, Cubic curve)
{
    const float middle = 317.f - 34.f * open;
    curve(213,304,331,304-94*open,468,304-60*open,600,middle);
    curve(600,middle,732,304-60*open,869,304-94*open,987,304);
}
template<class Cubic>
inline void lowerBootLid(float open, Cubic curve)
{
    const float middle = 317.f + 125.f * open;
    curve(987,304,868,304+155*open,734,304+142*open,600,middle);
    curve(600,middle,466,304+142*open,332,304+155*open,213,304);
}
}
