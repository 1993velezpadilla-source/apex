#pragma once
#include <algorithm>
#include <cmath>

namespace APEX::ParametricEQ
{
// Independent APEX design. All levels are in dB; coefficients are computed
// once per preparation. Observe raw magnitude before detector tilt.
struct SpectralAutoThreshold
{
    static constexpr float uninitialised = -145.0f;
    static constexpr double noiseFloorDb = -110.0;
    static constexpr double marginDb = 8.0;
    static constexpr double riseSeconds = 0.5;
    static constexpr double fallSeconds = 1.2;

    static double advance (float& baseline, double rawDb, double tiltDb,
                           double rangeDb, double rise, double fall) noexcept
    {
        if (! std::isfinite (rawDb) || rawDb <= noiseFloorDb)
            return 0.0; // Do not learn or boost numerical silence.
        rawDb = std::clamp (rawDb, noiseFloorDb, 48.0);
        if (! std::isfinite (baseline) || baseline < noiseFloorDb)
        {
            baseline = static_cast<float> (rawDb);
            return 0.0; // first useful observation establishes the baseline
        }
        const double old = baseline;
        const double threshold = std::clamp (old + (rangeDb >= 0.0 ? marginDb : -marginDb), -120.0, 0.0);
        const double coefficient = rawDb > old ? rise : fall;
        baseline = static_cast<float> (std::clamp (coefficient * old + (1.0 - coefficient) * rawDb, noiseFloorDb, 48.0));
        const double over = std::clamp (rawDb + tiltDb, -144.0, 48.0) - threshold;
        const double t = std::clamp ((over + 6.0) / 12.0, 0.0, 1.0);
        const double activation = t * t;
        return rangeDb >= 0.0 ? -rangeDb * activation : -rangeDb * (1.0 - activation);
    }
};
}
