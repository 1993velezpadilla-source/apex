#pragma once
namespace DAW {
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
