#include "PitchShifter.h"
#include <cassert>
#include <random>
#include <vector>

using namespace apex::v3;

static void checkDetector(double rate, int frames) {
    PitchDetector fast, direct(false);
    fast.prepare(frames);
    std::vector<float> input(frames);
    std::mt19937 rng(47);
    std::uniform_real_distribution<float> noise(-1.f, 1.f);
    for (double pitch : {82.4, 185.3, 410.7, 799.1}) {
        for (double amplitude : {0., .1, .25, .45}) {
            for (int i = 0; i < frames; ++i)
                input[i] = float(.6 * std::sin(i * 6.283185307 * pitch / rate) + amplitude * noise(rng));
            for (double threshold : {.7, .8, .9}) {
                auto a = fast.analyze(input.data(), frames, rate, 55, 1000, false, .004, true, threshold);
                auto b = direct.analyze(input.data(), frames, rate, 55, 1000, false, .004, true, threshold);
                assert(a.voiced == b.voiced && std::abs(a.hz-b.hz) < 1.e-5);
            }
        }
    }
}

static int trackedFrames(double tracking) {
    CorrectionController controller;
    assert(controller.prepare(48000, AcquisitionProfile::ExperimentalRecent10ms));
    Controls controls;
    controls.tracking = tracking;
    assert(controller.setControls(controls));
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> noise(-1.f, 1.f);
    int accepted = 0;
    for (int hop = 0; hop < 300; ++hop) {
        float x[480];
        double ratio[480];
        const double amplitude = .2 + .003 * (hop % 200);
        for (int i = 0; i < 480; ++i)
            x[i] = float(.65 * std::sin((480 * hop + i) * .029) + amplitude * noise(rng));
        controller.process(x, ratio, 480);
        accepted += controller.detectedHz() > 0.;
    }
    return accepted;
}

int main() {
    for (double rate : {44100., 48000., 96000.}) checkDetector(rate, int(std::ceil(rate * .04)));
    const int strict = trackedFrames(0), normal = trackedFrames(50), relaxed = trackedFrames(100);
    assert(strict < normal && normal < relaxed);
    for (int block : {64, 128, 192, 256, 512, 1024}) {
        VocalCorrectionPrototype dsp;
        assert(dsp.prepare(48000, TransportProfile::Standard25ms, AcquisitionProfile::ExperimentalRecent10ms));
        std::vector<float> x(block), y(block);
        int sample = 0;
        auto tone = [](int t){ return float(.3 * std::sin(t * (440. * 6.283185307 / 48000.))); };
        for (int i = 0; i < 60; ++i) {
            for (auto& value : x) value = tone(sample++);
            dsp.ingestBypassed(x.data(), block);
        }
        for (int j=0;j<block;++j) x[j]=tone(sample+j);
        dsp.process(x.data(), y.data(), block);
        assert(std::abs(y[0] - tone(sample - dsp.nominalDelaySamples())) < 1.e-6);
        for (int i = 1; i < block; ++i) assert(std::abs(y[i]-y[i-1]) < .025);
    }
    std::printf("Tracking accepted voiced hops: strict=%d default=%d relaxed=%d; FFT reference and bypass resume passed\n",
                strict, normal, relaxed);
}
