// Exercise emitted PCM while changing controls on an absolute sample timeline.
// Compare single-sample callbacks with host-sized callbacks at identical events.
// These are synthetic invariant checks, not a perceptual zipper-noise certificate.
#include "../../Source/TuneLiveCore/ApexTuneLiveRealtimeCore.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <vector>

namespace {
using namespace APEX::TuneLive;
constexpr double tau = 6.28318530717958647692;
constexpr int stages = 80;

DspSettings controls(int stage) {
    DspSettings p;
    p.correction = p.wet = 1.0f;
    p.retune = p.humanize = p.flexTune = p.vibratoPreserve = 0.0f;
    if (stage >= 12 && stage < 48) {
        p.key = stage * 5 % 12;
        p.scale = stage % 3;
        p.retune = stage % 3 == 0 ? 0.0f : stage % 3 == 1 ? 0.45f : 1.0f;
        p.humanize = stage % 2 ? 0.75f : 0.0f;
        p.flexTune = stage % 4 ? 0.0f : 0.5f;
        p.referenceHz = stage % 3 == 0 ? 432.0f : stage % 3 == 1 ? 440.0f : 442.0f;
        p.preserveFormants = stage % 2 == 0;
        p.vocalRange = stage % 4 == 0 ? VocalRange::High : VocalRange::Automatic;
        p.vibratoPreserve = stage % 5 == 0 ? 0.8f : 0.0f;
        p.wet = stage % 3 == 0 ? 0.0f : stage % 3 == 1 ? 0.2f : 1.0f;
        p.bypass = stage % 7 == 0;
        p.correction = stage % 13 == 0 ? 0.0f : 1.0f;
    }
    p.bypass = p.bypass || stage >= 60;
    return p;
}

struct Audio { std::vector<float> left, right; };

Audio source(int rate, int layout, int stageSamples) {
    const int frames = stageSamples * stages;
    Audio a{std::vector<float>(frames), std::vector<float>(frames)};
    double phase = 0.0;
    for (int i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / rate;
        const double hz = t < .45 ? 227.0 : t < .8 ? 449.0 : t < 1.1 ? 113.0 : 447.7;
        phase += tau * hz * std::exp2(.002 * std::sin(tau * 5.0 * t)) / rate;
        const bool gap = (t >= .57 && t < .578) || (t >= .95 && t < 1.05) ||
                         (t >= 1.35 && t < 1.358);
        const float voice = gap ? 0.0f : static_cast<float>(std::min(1.0, t / .004) *
            (.25 * std::sin(phase) + .14 * std::sin(2 * phase + .33) +
             .08 * std::sin(3 * phase + .6) + .031 * std::sin(4 * phase)));
        a.left[i] = layout == 1 ? 0.0f : voice;
        a.right[i] = layout == 1 ? voice : -.73f * voice;
    }
    return a;
}

Audio render(const Audio& dry, int rate, int layout, bool phaseMode,
             const std::array<int, 5>& pattern, int stageSamples) {
    Audio a = dry;
    const int channels = layout == 0 ? 1 : 2;
    auto core = std::make_unique<RealtimeCore>();
    core->prepare(rate, channels);
    core->setResearchPhaseSlew(phaseMode);
    std::size_t part = 0;
    for (int stage = 0; stage < stages; ++stage) {
        const auto p = controls(stage);
        const int end = (stage + 1) * stageSamples;
        for (int i = stage * stageSamples; i < end;) {
            const int n = std::min(end - i, pattern[part++ % pattern.size()]);
            float* data[]{a.left.data() + i, channels == 2 ? a.right.data() + i : nullptr};
            core->process(data, channels, n, p);
            i += n;
        }
    }
    if (core->latencySamples() != 0)
        throw "Tracking changed its sample delay";
    return a;
}

bool probe(int rate, int layout, bool phaseMode, int plan) {
    constexpr std::array<std::array<int, 5>, 3> patterns{{
        {{32, 64, 128, 256, 512}}, {{2048, 2048, 2048, 2048, 2048}},
        {{1, 7, 257, 521, 3}}
    }};
    const int stageSamples = rate / 40;
    const int frames = stageSamples * stages;
    const auto dry = source(rate, layout, stageSamples);
    const auto reference = render(dry, rate, layout, phaseMode, {{1, 1, 1, 1, 1}}, stageSamples);
    const auto candidate = render(dry, rate, layout, phaseMode, patterns[plan], stageSamples);
    double maxError = 0.0, peak = 0.0, finalDryError = 0.0, wetDifference = 0.0;
    double maxAddedStep = 0.0;
    bool finite = true, isolated = true;
    for (int c = 0; c < (layout == 0 ? 1 : 2); ++c) {
        const auto& a = c == 0 ? candidate.left : candidate.right;
        const auto& b = c == 0 ? reference.left : reference.right;
        const auto& in = c == 0 ? dry.left : dry.right;
        for (int i = 0; i < frames; ++i) {
            finite &= std::isfinite(a[i]);
            maxError = std::max(maxError, std::abs(static_cast<double>(a[i]) - b[i]));
            peak = std::max(peak, std::abs(static_cast<double>(a[i])));
            if (i > 0) {
                const double outputStep = std::abs(static_cast<double>(a[i]) - a[i - 1]);
                const double dryStep = std::abs(static_cast<double>(in[i]) - in[i - 1]);
                maxAddedStep = std::max(maxAddedStep, outputStep - dryStep);
            }
            if (i >= frames - rate / 8)
                finalDryError = std::max(finalDryError, std::abs(static_cast<double>(a[i]) - in[i]));
            if (i >= 56 * stageSamples && i < 60 * stageSamples)
                wetDifference = std::max(wetDifference, std::abs(static_cast<double>(a[i]) - in[i]));
            if (layout == 1 && c == 0)
                isolated &= a[i] == 0.0f;
        }
    }
    const bool pass = finite && isolated && maxError == 0.0 && finalDryError == 0.0 &&
                      wetDifference > .02 && peak < 2.0 &&
                      maxAddedStep < .05 * std::max(1.0, 44100.0 / rate);
    std::cout << "automation rate=" << rate << " layout=" << layout
              << " phase=" << phaseMode << " plan=" << plan
              << " partition_error=" << maxError << " final_bypass_error=" << finalDryError
              << " active_wet_difference=" << wetDifference << " peak=" << peak
              << " max_added_step=" << maxAddedStep
              << " pass=" << pass << '\n';
    return pass;
}
}

int main() {
    bool pass = true;
    int cases = 0;
    for (int rate : {8000, 44100, 48000, 96000, 192000})
        for (int layout = 0; layout < 3; ++layout)
            for (bool phaseMode : {false, true})
                for (int plan = 0; plan < 3; ++plan) {
                    pass = probe(rate, layout, phaseMode, plan) && pass;
                    ++cases;
                }
    std::cout << "TRACKING_AUTOMATION cases=" << cases << " pass=" << pass << '\n';
    return pass ? 0 : 1;
}
