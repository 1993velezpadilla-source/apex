#pragma once
#include <algorithm>
#include <cmath>
namespace apex::research {
// Offline candidate only: calibrated PR0, peak -40..-18 dBFS, 1 kHz.
// No production routing. Independent state per channel.
class QuietColorStage {
public:
    static constexpr double a = -0.04681242759679967;
    static constexpr double b = -0.005176228893698945;
    static constexpr double p = 0.7689285714285715;
    void prepare(double fs) noexcept {
        fs = std::isfinite(fs) && fs >= 8000.0 ? fs : 48000.0;
        alpha = std::exp(-6.2831853071795864769 * 5.0 / fs);
        reset();
    }
    void reset() noexcept { dc = 0.0; }
    double process(double x) noexcept {
        if (!std::isfinite(x)) x = 0.0;
        // Bound the experimental residual outside its measured domain.
        const double z = std::clamp(x, -0.126, 0.126);
        const double even = a*z*z;
        dc += (1.0-alpha)*(even-dc);
        return x + even-dc + b*z*std::pow(std::abs(z),p);
    }
private:
    double alpha = 0.9993457156679053, dc = 0.0;
};
}
