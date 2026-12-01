#pragma once
// APEX V3 independent experimental frame detector; no vendor implementation.
// Standalone: c++ -std=c++17 -O2 -Wall -Wextra -Werror PitchDetector.cpp -o pitch && ./pitch
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <limits>

namespace apex::v3 {
struct PitchEstimate { bool voiced; double hz; double confidence; };
class PitchDetector {
    static constexpr int maxLag = 2048;
    std::array<double, maxLag + 2> corr{};
public:
    // Frame-based normalized autocorrelation. No heap allocation, no host calls.
    // One instance per processing stream; not safe for concurrent calls.
    PitchEstimate analyze(const float* x, int n, double sr, double low = 55, double high = 1000) noexcept {
        constexpr PitchEstimate invalid{false, 0, 0};
        if (!x || n < 32 || n > 8192 || !std::isfinite(sr) || sr < 8000 || sr > 96000 ||
            !std::isfinite(low) || !std::isfinite(high) || low < 40 || high <= low || high > sr / 4) return invalid;
        const int lo = std::max(2, static_cast<int>(std::floor(sr / high)));
        const int hi = static_cast<int>(std::ceil(sr / low));
        if (hi > maxLag || hi <= lo || n < 2 * hi + 2) return invalid;
        const int span = n - hi - 1;
        double sx = 0, xx = 0;
        for (int i = 0; i < n; ++i) {
            if (!std::isfinite(x[i])) return invalid;
            if (i < span) { sx += x[i]; xx += double(x[i]) * x[i]; }
        }
        const double vx = xx - sx * sx / span;
        if (vx <= span * 1e-10) return invalid;
        for (int lag = lo - 1; lag <= hi + 1; ++lag) {
            double sy = 0, yy = 0, xy = 0;
            for (int i = 0; i < span; ++i) {
                const double a = x[i], b = x[i + lag];
                sy += b; yy += b * b; xy += a * b;
            }
            const double vy = yy - sy * sy / span;
            corr[lag] = vy > span * 1e-10 ? std::clamp((xy - sx * sy / span) / std::sqrt(vx * vy), -1.0, 1.0) : 0;
        }
        double best = 0;
        for (int lag = lo; lag <= hi; ++lag)
            if (corr[lag] >= corr[lag - 1] && corr[lag] >= corr[lag + 1]) best = std::max(best, corr[lag]);
        if (best < 0.8) return invalid;
        for (int lag = lo; lag <= hi; ++lag) {
            const double a = corr[lag - 1], b = corr[lag], c = corr[lag + 1];
            if (b < 0.95 * best || b < a || b < c) continue;
            const double d = a - 2 * b + c;
            const double offset = d < -1e-12 ? std::clamp(0.5 * (a - c) / d, -0.5, 0.5) : 0;
            const double hz = sr / (lag + offset);
            if (hz >= low * 0.995 && hz <= high * 1.005) return {true, hz, b};
        }
        return invalid;
    }
};
}

