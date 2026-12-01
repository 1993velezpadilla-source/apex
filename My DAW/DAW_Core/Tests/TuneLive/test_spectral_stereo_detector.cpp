// Exercise actual production DSP with opposite-polarity microphones whose
// relative gain crosses the former stateless 1.2x channel-selection threshold.
// Verify F0 continuity, finite wet PCM, PDC, right-only input and reset/reuse.
#include "../../Source/TuneLiveCore/ApexTuneLiveDspCore.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <vector>

using namespace APEX::TuneLive;
namespace {
constexpr double tau = 6.2831853071795864769;
struct Measurement {
    int voiced = 0, observed = 0;
    double maxCents = 0.0, maxStep = 0.0;
    bool finite = true;
};
Measurement run(DspCore& core, int rate, bool inverted, bool rightOnly, bool fragmented)
{
    const int frames = 2 * rate;
    const double hz = 220.0 * std::exp2(30.0 / 1200.0);
    std::vector<float> left(frames), right(frames);
    double phase = 0.0;
    for (int i = 0; i < frames; ++i) {
        phase += tau * hz / rate;
        const float voice = float(.25 * std::sin(phase) + .04 * std::sin(2 * phase));
        left[i] = rightOnly ? 0.0f : voice;
        right[i] = voice * float((inverted ? -1.0 : 1.0)
            * (1.2 + .15 * std::sin(tau * 17 * i / rate)));
    }
    DspSettings s;
    s.correction = s.wet = 1.0f;
    s.retune = s.humanize = s.flexTune = s.vibratoPreserve = 0.0f;
    s.stability = .24f;
    constexpr std::array<int, 7> partitions{{1, 7, 32, 64, 128, 257, 521}};
    Measurement m;
    for (int i = 0, k = 0; i < frames; ++k) {
        // Cap at the measurement boundary so every schedule observes the
        // identical sample positions, including oversized host callbacks.
        const int checkpoint = 256 - i % 256;
        const int n = std::min({frames - i, checkpoint,
            fragmented ? partitions[std::size_t(k) % partitions.size()] : 64});
        float* data[] = {left.data() + i, right.data() + i};
        core.process(data, 2, n, s);
        i += n;
        if (i > rate / 4 && i % 256 == 0) {
            ++m.observed;
            const double f = core.frequencyHz();
            if (f > 0.0) {
                ++m.voiced;
                m.maxCents = std::max(m.maxCents, std::abs(1200.0 * std::log2(f / hz)));
            }
        }
    }
    for (int i = 0; i < frames; ++i) {
        m.finite &= std::isfinite(left[i]) && std::isfinite(right[i]);
        if (i > 0) {
            m.maxStep = std::max({m.maxStep, std::abs(double(left[i]) - left[i-1]),
                std::abs(double(right[i]) - right[i-1])});
        }
    }
    return m;
}
}
int main()
{
    bool ok = true;
    for (const int rate : {44100, 48000, 96000})
        for (const auto profile : {ShifterProfile::HighQuality40ms, ShifterProfile::Experimental18ms})
            for (const bool fragmented : {false, true}) {
                DspCore core;
                core.prepare(rate, 128, 2, profile, StudioControlClock::ResearchFixed1ms);
                for (const int scenario : {0, 1, 2}) {
                    // Reset must restore channel ownership after right-only use.
                    core.reset();
                    const auto m = run(core, rate, scenario != 2, scenario == 1, fragmented);
                    const bool pass = m.finite && m.observed > 0
                        && m.voiced == m.observed && m.maxCents < 2.0 && m.maxStep < .12;
                    std::cout << "STEREO_DETECTOR rate=" << rate
                        << " profile_ms=" << (profile == ShifterProfile::HighQuality40ms ? 40 : 18)
                        << " fragmented=" << fragmented << " scenario=" << scenario
                        << " voiced=" << m.voiced << '/' << m.observed
                        << " max_cents=" << m.maxCents << " max_pcm_step=" << m.maxStep
                        << " pdc=" << core.latencySamples() << " pass=" << pass << '\n';
                    ok &= pass;
                }
            }
    return ok ? 0 : 1;
}
