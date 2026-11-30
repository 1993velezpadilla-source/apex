#include "../../Source/VocalTuneCore/ApexTuneRenderCore.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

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

        // Gain-only edits use original PCM, with the existing per-note edge
        // ramps. Full neutral and no-note renders must have zero coloration.
        note.formantShift = 0; note.gainDb = -6;
        auto gainOnly = ApexTuneRenderCore::renderClipMono(source.data(), count, rate, a, {note}, {});
        check(gainOnly.success && std::abs(gainOnly.audio[static_cast<size_t>(count/4)]
              - source[static_cast<size_t>(count/4)]*std::pow(10.0f,-6.0f/20)) < 1e-6f,
              "gain-only edit retains source position and requested gain");
        auto noNotes = ApexTuneRenderCore::renderClipMono(source.data(), count, rate, a, {}, {});
        check(noNotes.success && noNotes.audio == source, "no-note render preserves original PCM");

        // A real octave edit must alter audio pitch; PDC tests alone must not
        // allow an always-dry implementation to pass.
        for (int i=0;i<count;++i)
            source[static_cast<size_t>(i)] = static_cast<float>(0.2*std::sin(
                juce::MathConstants<double>::twoPi*220*i/rate));
        note.gainDb=0; note.targetMidi=69;
        auto pitched = ApexTuneRenderCore::renderClipMono(source.data(),count,rate,a,{note},{});
        check(pitched.success, "actual octave render succeeds");
        if (pitched.success) {
            int crossings=0; double firstCross=0,lastCross=0;
            for (int i=count/3+1;i<count*2/3;++i) {
                const float x=pitched.audio[static_cast<size_t>(i-1)], y=pitched.audio[static_cast<size_t>(i)];
                if (x<=0 && y>0) {
                    const double at=(i-1)-x/static_cast<double>(y-x);
                    if (crossings==0) firstCross=at;
                    lastCross=at; ++crossings;
                }
            }
            const double hz=crossings>1 ? (crossings-1)*rate/(lastCross-firstCross) : 0;
            std::cout << "octave_output_hz=" << hz << '\n';
            check(std::abs(hz-440)<2, "independent output estimator confirms actual pitch shift");
        }

        // Protection is the union of intervals. Later ramps must not restore
        // wet audio inside an earlier overlapping consonant, in either order.
        const int s=count/3, e=count*2/3;
        ApexSibilantRegion left{s,e,-20}, right{s+count/10,e+count/10,-20};
        for (auto regions : {std::vector<ApexSibilantRegion>{left,right},
                             std::vector<ApexSibilantRegion>{right,left}}) {
            auto protectedAudio=ApexTuneRenderCore::renderClipMono(source.data(),count,rate,a,{note},regions);
            bool exact=protectedAudio.success;
            for(int i=s;exact && i<e+count/10;++i)
                exact=protectedAudio.audio[static_cast<size_t>(i)]==source[static_cast<size_t>(i)];
            check(exact,"overlapping consonants stay exactly dry in either interval order");
        }

        note.targetMidi=57; note.formantShift=2;
        for (int shortCount : {1,31,200}) {
            auto shortAnalysis=analysisFor(shortCount,rate);
            std::vector<float> shortSource(static_cast<size_t>(shortCount),0);
            shortSource.back()=0.3f;
            note.endSample=shortCount;
            auto shortWet=ApexTuneRenderCore::renderClipMono(shortSource.data(),shortCount,rate,shortAnalysis,{note},{});
            check(shortWet.success && shortWet.audio.size()==shortSource.size()
                  && std::all_of(shortWet.audio.begin(),shortWet.audio.end(),[](float x){return std::isfinite(x);}),
                  "clip shorter than spectral latency drains safely");
        }
        const float nan=std::numeric_limits<float>::quiet_NaN();
        source[0]=nan;
        auto poisoned=ApexTuneRenderCore::renderClipMono(source.data(),count,rate,a,{},{});
        check(!poisoned.success && poisoned.audio.empty(),"poisoned source cannot replace valid cached audio");
        source[0]=0;
        auto invalidRate=ApexTuneRenderCore::renderClipMono(source.data(),count,
            std::numeric_limits<double>::infinity(),a,{},{});
        check(!invalidRate.success && invalidRate.audio.empty(),"non-finite sample rate is rejected");
    }
    std::cout << "failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
