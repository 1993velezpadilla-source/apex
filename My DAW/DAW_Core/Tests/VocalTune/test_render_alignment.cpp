#include "../../Source/VocalTuneCore/ApexTuneRenderCore.h"
#include <algorithm>
#include <cmath>
#include <iostream>

using namespace apex::vocaltune;
static int failures = 0;
static void check(bool ok, const char* label) {
    std::cout << (ok ? "PASS " : "FAIL ") << label << '\n';
    if (!ok) ++failures;
}

static ApexTuneAnalysis analysisFor(int count, double rate) {
    ApexTuneAnalysis a;
    a.numSourceSamples = count;
    a.sampleRate = rate;
    a.frames.resize(static_cast<size_t>((count + a.hopSamples - 1) / a.hopSamples));
    for (auto& f : a.frames) { f.f0Hz = 220; f.voiced = true; f.confidence = 1; }
    return a;
}

static int peakAt(const std::vector<float>& v, int first, int last) {
    int best = first;
    for (int i = first; i < last; ++i)
        if (std::abs(v[static_cast<size_t>(i)]) > std::abs(v[static_cast<size_t>(best)])) best = i;
    return best;
}

int main() {
    for (double rate : {44100.0, 48000.0, 96000.0}) {
        const int count = static_cast<int>(rate / 2);
        auto a = analysisFor(count, rate);
        std::vector<float> source(static_cast<size_t>(count), 0);
        source[static_cast<size_t>(count / 4)] = 0.7f;
        source[static_cast<size_t>(count - 37)] = -0.5f;
        ApexTuneNote note;
        note.startSample = 0; note.endSample = count;
        note.detectedMidi = note.targetMidi = 57;
        auto dry = ApexTuneRenderCore::renderClipMono(source.data(), count, rate, a, {note}, {});
        check(dry.success && dry.audio == source, "neutral edits preserve exact source including tail");

        // Force real spectral processing even at unity pitch through a formant
        // edit. Impulse position must survive input+output PDC and tail drain.
        note.formantShift = 2;
        for (int block : {32, 257, 512}) {
            ApexTuneRenderCore::Params p;
            p.processingBlockSize = block;
            auto wet = ApexTuneRenderCore::renderClipMono(source.data(), count, rate, a, {note}, {}, p);
            check(wet.success && wet.audio.size() == source.size(), "spectral duration is retained");
            if (!wet.success || wet.audio.size() != source.size()) continue;
            check(std::all_of(wet.audio.begin(), wet.audio.end(), [](float x){return std::isfinite(x);}),
                  "spectral output is finite");
            const int peak = peakAt(wet.audio, count / 8, count / 2);
            const int tail = peakAt(wet.audio, count * 3 / 4, count);
            std::cout << "rate=" << rate << " block=" << block << " impulse_offset="
                      << peak-count/4 << " tail_offset=" << tail-(count-37) << '\n';
            check(std::abs(peak-count/4) <= 2, "spectral transient stays on its source sample");
            check(std::abs(tail-(count-37)) <= 2 && std::abs(wet.audio[static_cast<size_t>(tail)]) > 0.05f,
                  "spectral tail is drained and aligned");
        }
    }
    std::cout << "failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
