#pragma once
// APEX V3 experimental independent implementation; no vendor code or tables.
// Standalone test: c++ -std=c++17 -O2 -Wall -Wextra -Werror TonalTarget.cpp -o tonal && ./tonal
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <initializer_list>

namespace apex::v3 {
struct Target { bool valid; int midi; double hz; double ratio; };
// mask: pitch classes relative to root. Range: standard MIDI 0..127.
// Independent policy: nearest note in log-frequency, lower note on ties.
inline Target selectTarget(double hz, double a4, unsigned root, std::uint16_t mask) noexcept {
    const Target invalid{false, -1, 0.0, 1.0};
    if (!std::isfinite(hz) || !std::isfinite(a4) || hz <= 0 || a4 <= 0 || root >= 12 || (mask & 0xfffU) == 0) return invalid;
    const double pitch = 69.0 + 12.0 * (std::log2(hz) - std::log2(a4));
    if (!std::isfinite(pitch) || pitch < -0.5 || pitch > 127.5) return invalid;
    int best = -1;
    double distance = std::numeric_limits<double>::infinity();
    for (int n = 0; n < 128; ++n) {
        if ((mask & (1U << ((static_cast<unsigned>(n) + 12U - root) % 12U))) == 0) continue;
        const double d = std::abs(pitch - n);
        if (d < distance - 1e-10) { best = n; distance = d; }
    }
    if (best < 0) return invalid;
    const double target = a4 * std::exp2((best - 69) / 12.0);
    const double ratio = target / hz;
    if (!std::isfinite(target) || target <= 0 || !std::isfinite(ratio) || ratio <= 0) return invalid;
    return {true, best, target, ratio};
}
}

