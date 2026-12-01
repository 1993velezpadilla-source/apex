#include "PitchDetector.h"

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
