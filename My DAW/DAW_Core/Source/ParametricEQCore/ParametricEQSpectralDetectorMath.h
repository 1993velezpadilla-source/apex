#pragma once
#include <algorithm>
#include <cmath>
#include <complex>

namespace APEX::ParametricEQ
{
struct SpectralDetectorMath
{
    // Equivalent to 20*log10(max(1e-10, abs(x)*scale)) for the
    // bounded float-derived FFT domain. Fallback for exceptional inputs.
    static double levelDb (const std::complex<double>& x, double scale,
                           double scaleSquared) noexcept
    {
        const double power = std::norm (x) * scaleSquared;
        if (! std::isfinite (power) || power == 0.0)
            return 20.0 * std::log10 (std::max (1.0e-10, std::abs (x) * scale));
        return 10.0 * std::log10 (std::max (1.0e-20, power));
    }
};
}
