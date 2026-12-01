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

int main() {
    constexpr double pi = 3.14159265358979323846;
    apex::v3::PitchDetector detector;
    std::array<float, 4096> frame{};
    unsigned checks = 0, failures = 0, voiced = 0;
    double worstCents = 0;
    auto check = [&](bool pass) { ++checks; if (!pass) ++failures; };
    for (double sr : {16000., 44100., 48000., 96000.}) {
        for (double hz : {55., 65.4, 82.4, 110., 146.83, 220., 329.63, 440., 659.25, 880., 1000.}) {
            for (int shape = 0; shape < 3; ++shape) {
                for (unsigned i = 0; i < frame.size(); ++i) {
                    const double p = 2 * pi * hz * i / sr + 0.37;
                    frame[i] = static_cast<float>(shape == 0 ? 0.5 * std::sin(p) : shape == 1 ? 0.25 * std::sin(p) + 0.45 * std::sin(2*p) + 0.15 * std::sin(3*p) : 0.08 * std::sin(p) + 0.15);
                }
                auto r = detector.analyze(frame.data(), int(frame.size()), sr);
                check(r.voiced);
                if (r.voiced) {
                    ++voiced;
                    const double cents = std::abs(1200 * std::log2(r.hz / hz));
                    worstCents = std::max(worstCents, cents);
                    check(cents < 4);
                    check(r.confidence >= 0.75 && r.confidence <= 1);
                    if (cents >= 4) std::printf("error sr=%.0f hz=%.2f shape=%d estimate=%.2f cents=%.2f\n", sr,hz,shape,r.hz,cents);
                }
            }
        }
        frame.fill(0); check(!detector.analyze(frame.data(), int(frame.size()), sr).voiced);
        frame.fill(0.2f); check(!detector.analyze(frame.data(), int(frame.size()), sr).voiced);
        std::uint32_t seed = 1234567;
        for (auto& s : frame) { seed = seed * 1664525U + 1013904223U; s = float(double(seed) / 4294967296.0 - 0.5); }
        check(!detector.analyze(frame.data(), int(frame.size()), sr).voiced);
        frame[19] = std::numeric_limits<float>::quiet_NaN(); check(!detector.analyze(frame.data(), int(frame.size()), sr).voiced);
    }
    check(!detector.analyze(nullptr, 4096, 48000).voiced);
    check(!detector.analyze(frame.data(), 12, 48000).voiced);
    check(!detector.analyze(frame.data(), 4096, 0).voiced);
    check(!detector.analyze(frame.data(), 4096, 48000, 400, 200).voiced);
    std::printf("%u checks; %u failures; %u voiced frames; worst error %.4f cents\n", checks, failures, voiced, worstCents);
    return failures != 0;
}
