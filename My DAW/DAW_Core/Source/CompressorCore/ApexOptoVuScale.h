#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace APEX::Compressor
{
// Original APEX display-only mapping, based on standard moving-coil VU
// amplitude deflection. The UAD LA-2A Silver manual shows this labelled
// scale, but does not disclose its exact internal meter implementation.
// https://help.uaudio.com/hc/en-us/articles/4419496124180-Teletronix-LA-2A-Leveler-Collection-Manual
// https://www.svconline.com/news/understanding-volume-unit-364555
struct OptoVuScale final
{
    inline static constexpr std::array<int,11> labels{{-20,-10,-7,-5,-3,-2,-1,0,1,2,3}};
    inline static constexpr std::array<int,4> minorTicks{{-15,-8,-6,-4}};
    static constexpr float minAngle=-1.04f, maxAngle=1.04f;

    static float deflection(float db) noexcept
    {
        if(!std::isfinite(db)) return 0.0f;
        // Full scale = +3 VU. Zero VU is about 70.8% of the arc.
        return std::pow(10.0f,(std::clamp(db,-120.0f,3.0f)-3.0f)/20.0f);
    }

    static float angle(float normalised) noexcept
    {
        return minAngle+(maxAngle-minAngle)*std::clamp(normalised,0.0f,1.0f);
    }

    static float gainReduction(float positiveReductionDb) noexcept
    {
        return deflection(-std::max(0.0f,positiveReductionDb));
    }

    static float output(float indicatedDbfs,int mode) noexcept
    {
        // Preserve existing APEX digital reference levels; these have not
        // been independently measured against the Silver meter.
        return deflection(indicatedDbfs-(mode==1?-12.0f:-6.0f));
    }
};
} // namespace APEX::Compressor
