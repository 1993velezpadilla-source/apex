#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace APEX::ParametricEQ
{
// Opt-in independent prototype, defined only on the clamped spectral gain
// domain. Prepare on the control thread. No allocation or lazy initialisation.
template <bool Enabled>
class SpectralGainTable final
{
public:
    static constexpr int kIntervals = 256;
    void prepare() noexcept
    {
        if constexpr (Enabled)
            for (int i = 0; i <= kIntervals; ++i)
                values_[static_cast<std::size_t> (i)] =
                    std::pow (10.0, (-24.0 + 48.0 * i / kIntervals) / 20.0);
    }

    double operator() (double db) const noexcept
    {
        if constexpr (Enabled)
        {
            if (! std::isfinite (db) || db < -24.0 || db > 24.0)
                return std::pow (10.0, db / 20.0);
            constexpr double k = 0.1151292546497022842;
            const double u = (db + 24.0) * (kIntervals / 48.0);
            const int i = std::min (kIntervals, static_cast<int> (u + 0.5));
            const double z = (db - (-24.0 + 48.0 * i / kIntervals)) * k;
            return values_[static_cast<std::size_t> (i)]
                * (1.0 + z * (1.0 + z * (0.5 + z * (1.0 / 6.0 + z / 24.0))));
        }
        else
            return std::pow (10.0, db / 20.0);
    }
private:
    std::array<double, Enabled ? kIntervals + 1 : 0> values_ {};
};
}
