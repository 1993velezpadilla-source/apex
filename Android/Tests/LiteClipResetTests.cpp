// Standalone JUCE console target, C++17. Link juce::juce_audio_processors
// and juce::juce_dsp, generate JuceHeader.h, and add the same Signalsmith
// Stretch and Linear include roots as the application. Build this file alone
// with APEX_LITE=1. On a host, select the Android branch after JUCE headers.
#include <JuceHeader.h>
#if !JUCE_ANDROID
 #undef JUCE_ANDROID
 #define JUCE_ANDROID 1
#endif
#if !APEX_LITE
 #error This test requires APEX_LITE=1
#endif
#include "../../My DAW/DAW_Core/Builds/VisualStudio2026/ArrangementEditor/ClipIndependentPitchCore.h"
#include "../../My DAW/DAW_Core/Builds/VisualStudio2026/ArrangementEditor/TimePitchDSPCore.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace ArrangementEditor;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"failed line %d\n",__LINE__); std::abort(); } } while(false)
static int samples = 0;

static void compareState(const ClipIndependentPitchCore& a, const ClipIndependentPitchCore& b)
{
    CHECK(a.getCurrentPitchFactor() == b.getCurrentPitchFactor());
    CHECK(a.getCurrentPitchSemitones() == b.getCurrentPitchSemitones());
    CHECK(a.latencySamples() == b.latencySamples());
    CHECK(a.activeInputLeadSamples() == b.activeInputLeadSamples());
    CHECK(a.requiredStartupPreRollSamples(1.0) == b.requiredStartupPreRollSamples(1.0));
}

int main()
{
    // The reference performs every transport reset unconditionally.
    ClipIndependentPitchCore reference, lite;
    TimePitchDSPCore fullDsp, liteDsp;
    for (const int rate : {44100, 48000, 96000})
    for (const int n : {64, 192, 512, 2048})
    {
        for (auto* p : {&reference, &lite}) p->prepare(rate,n,2);
        for (auto* d : {&fullDsp, &liteDsp}) d->prepare(rate,n);
        CHECK(lite.resetIfRequired());
        CHECK(liteDsp.resetIfRequired());
        reference.reset();
        fullDsp.reset();
        CHECK(!lite.resetIfRequired());
        CHECK(!liteDsp.resetIfRequired());
        compareState(reference,lite);

        std::vector<float> left(lite.maxInputPreRollSamples() + n*10), right(left.size());
        std::vector<float> ramp(n);
        for (size_t i=0; i<left.size(); ++i)
        {
            left[i] = float(int(i*43%127)-63) / 128.f;
            right[i] = float(int(i*71%97)-48) / 128.f;
        }
        for (int i=0; i<n; ++i) ramp[i] = -2.f + 4.f * i / n;
        const float* src[] = {left.data(), right.data()};
        std::vector<float> a(2*n), b(2*n);
        float* outA[] = {a.data(), a.data()+n};
        float* outB[] = {b.data(), b.data()+n};

        ClipPitchProcessParams params;
        params.sampleRate = rate;
        params.pitchSemitones = 3.0;
        params.startupPreRollSamples = lite.requiredStartupPreRollSamples(1.0);
        CHECK(params.startupPreRollSamples > 0);
        CHECK(reference.prepareStartupSeekForTests(src,2,params) == lite.prepareStartupSeekForTests(src,2,params));
        compareState(reference,lite);
        reference.reset();
        CHECK(lite.resetIfRequired());
        CHECK(!lite.resetIfRequired());
        params.startupPreRollSamples = 0;
        reference.processSubBlocks(src,outA,2,n,n,params,false);
        lite.processSubBlocks(src,outB,2,n,n,params,false);
        reference.reset();
        CHECK(lite.resetIfRequired());
        CHECK(!lite.resetIfRequired());
        for (int block=0; block<80; ++block)
        {
            // Include bypass, a silent input, pitch ramps, stretch and seeks.
            std::vector<float> silence(left.size());
            const float* quiet[] = {silence.data(), silence.data()};
            auto input = block%11 == 0 ? quiet : src;
            params.pitchSemitones = block%12 == 0 ? 0.0 : 3.0;
            params.stretchRatio = block%3 == 1 ? 1.25 : 1.0;
            params.pitchRampData = block%4 == 1 ? ramp.data() : nullptr;
            params.pitchRampLength = n;
            reference.processBlock(input,outA,2,n,params);
            lite.processBlock(input,outB,2,n,params);
            CHECK(std::memcmp(a.data(),b.data(),2*n*sizeof(float)) == 0);
            samples += 2*n;
            compareState(reference,lite);

            auto state = fullDsp.getState();
            state.pitchSemitones = block%7 == 0 ? 0.0 : 2.0;
            fullDsp.setState(state);
            liteDsp.setState(state);
            TimePitchRenderRequest req;
            req.sourceData = input[0];
            req.sourceTotalSamples = int(left.size());
            req.sourceEndSample = req.sourceTotalSamples;
            req.outputSampleRate = rate;
            req.numOutputSamples = n;
            req.state = state;
            req.outputData = a.data(); fullDsp.renderClipSegment(req);
            req.outputData = b.data(); liteDsp.renderClipSegment(req);
            CHECK(std::memcmp(a.data(),b.data(),n*sizeof(float)) == 0);
            samples += n;

            if (block%24 == 0)
            {
                reference.reset(); fullDsp.reset();
                CHECK(lite.resetIfRequired());
                CHECK(liteDsp.resetIfRequired());
                reference.reset(); fullDsp.reset();
                CHECK(!lite.resetIfRequired());
                CHECK(!liteDsp.resetIfRequired());
                compareState(reference,lite);
            }
        }
        auto state = liteDsp.getState();
        liteDsp.reset();
        state.pitchSemitones += 1.0;
        liteDsp.setState(state);
        CHECK(liteDsp.resetIfRequired());
        CHECK(!liteDsp.resetIfRequired());
        fullDsp.setState(state);
    }
    std::printf("APEX_LITE_RESET_PASS exactChannelSamples=%d\n",samples);
}
