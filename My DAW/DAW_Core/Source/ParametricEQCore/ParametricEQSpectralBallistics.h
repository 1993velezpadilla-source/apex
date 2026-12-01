#pragma once
#include <algorithm>
#include <cmath>

namespace APEX::ParametricEQ
{
// Independent APEX adaptive timing law. Coefficients are designed per band
// per FFT hop; the bin loop only interpolates bounded coefficients.
struct SpectralBallistics
{
    double attackFast = 0.0, attackSlow = 0.0;
    double releaseFast = 0.0, releaseSlow = 0.0;

    static SpectralBallistics prepare (double hopSeconds, double attackSeconds,
                                       double releaseSeconds) noexcept
    {
        const auto pole = [hopSeconds] (double seconds, double lo, double hi)
        { return std::exp (-hopSeconds / std::clamp (seconds, lo, hi)); };
        return { pole (attackSeconds * 0.5, 0.0005, 5.0),
                 pole (attackSeconds * 2.0, 0.0005, 5.0),
                 pole (releaseSeconds * 0.5, 0.001, 20.0),
                 pole (releaseSeconds * 2.0, 0.001, 20.0) };
    }

    double coefficient (double target, double state, double hz, bool attacking) const noexcept
    {
        const double frequency = std::max (0.0, hz);
        return coefficientFromWeight (target, state, frequency / (frequency + 1000.0), attacking);
    }

    double coefficientFromWeight (double target, double state, double high, bool attacking) const noexcept
    {
        const double urgency = std::clamp (std::abs (target - state) / 12.0, 0.0, 1.0);
        // Low bins respond more conservatively; large attacks are faster,
        // while large releases are slower to avoid abrupt gain recovery.
        const double fast = attacking ? high * (0.25 + 0.75 * urgency)
                                      : high * (1.0 - 0.75 * urgency);
        const double a = attacking ? attackFast : releaseFast;
        const double b = attacking ? attackSlow : releaseSlow;
        return b + fast * (a - b);
    }
};
}
