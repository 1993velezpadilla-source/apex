#include <JuceHeader.h>
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipSplitCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipGroupEditCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipTimePitchBridgeCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ArrangementClipModel.h"
#include "../../../Source/SoundEngineCore/ApexIdentityFallbackReadPlanCore.h"
#include "../../../Source/SoundEngineCore/ApexClipGainFadeCore.h"
#include <cmath>
#include <vector>
#include <algorithm>
#include <limits>

using namespace ArrangementEditor;

class ClipSplitCoreTests final : public juce::UnitTest
{
public:
    ClipSplitCoreTests() : juce::UnitTest ("clip-split-algebra.v1", "APEX.Arrangement") {}

    void runTest() override
    {
        beginTest ("same-rate 44100/44100 split at midpoint");
        testSplitAlgebra (44100.0, 44100.0);

        beginTest ("same-rate 48000/48000 split at midpoint");
        testSplitAlgebra (48000.0, 48000.0);

        beginTest ("cross-rate 44100/48000 split at midpoint");
        testSplitAlgebra (44100.0, 48000.0);

        beginTest ("cross-rate 48000/44100 split at midpoint");
        testSplitAlgebra (48000.0, 44100.0);

        beginTest ("nonzero source start and offset");
        testNonzeroSourceStartAndOffset();

        beginTest ("split inside block-sized interval");
        testBlockSizedInterval();

        beginTest ("left/right timeline contiguity");
        testTimelineContiguity();

        beginTest ("left/right source contiguity");
        testSourceContiguity();

        beginTest ("outer fades preserved cut-edge fades zero");
        testFadePreservation();

        beginTest ("timePitch copied exactly");
        testTimePitchInheritance();

        beginTest ("invalid start/end split rejected");
        testInvalidSplitsRejected();

        beginTest("Tuned Split preserves production identity reads and outer fade gain");
        using Read = DAW::SoundEngine::ApexIdentityFallbackReadPlanCore;
        using Gain = DAW::SoundEngine::ApexClipGainFadeCore;
        for (double engineRate : {44100.0, 48000.0})
            for (int ratio : {1, 2, 4})
                for (bool reversed : {false, true})
                    for (int cut : {17, 64, 127, 191})
                        for (int shape : {0, 1, 2, 3})
                        {
                            constexpr int frames = 256, start = 37;
                            const int end = start + frames * ratio;
                            const int boundary = reversed ? end - cut * ratio : start + cut * ratio;
                            const int ls = reversed ? boundary : start;
                            const int le = reversed ? end : boundary;
                            const int rs = reversed ? start : boundary;
                            const int re = reversed ? boundary : end;
                            constexpr int fadeIn = 16, fadeOut = 32;
                            expect(ClipSplitCore::preservesIdentityReadAtSplit(start, end, end+7,
                                ls, le, rs, re, cut, frames-cut, engineRate*ratio, engineRate,
                                reversed, fadeIn, fadeOut));
                            bool same = true;
                            for (int i = 0; i < frames; ++i)
                            {
                                const bool left = i < cut;
                                const int local = left ? i : i-cut;
                                const auto original = Read::makeReadPlan(0,i,double(ratio),reversed,start,end,end+7);
                                const auto split = Read::makeReadPlan(0,local,double(ratio),reversed,
                                    left?ls:rs,left?le:re,end+7);
                                const float originalGain = Gain::fade(i,frames,fadeIn,fadeOut,shape,shape);
                                const float splitGain = Gain::fade(local,left?cut:frames-cut,
                                    left?fadeIn:0,left?0:fadeOut,shape,shape);
                                same = same && original.valid && split.valid
                                    && original.sourceIndex == split.sourceIndex && originalGain == splitGain;
                            }
                            expect(same,"Every steady-state source sample and fade coefficient must match");
                            expect(!ClipSplitCore::preservesIdentityReadAtSplit(start,end,end+7,
                                ls,le,rs,re,cut,frames-cut,engineRate*ratio,engineRate,reversed,cut+1,fadeOut));
                            expect(!ClipSplitCore::preservesIdentityReadAtSplit(start,end,end+7,
                                ls,le,rs,re,cut,frames-cut,engineRate*ratio,engineRate,reversed,fadeIn,frames-cut+1));
                            expect(!ClipSplitCore::preservesIdentityReadAtSplit(start,end,end+7,
                                ls,le,rs,re,cut,frames-cut,44100.0,48000.0,reversed,fadeIn,fadeOut));
                            expect(!ClipSplitCore::preservesIdentityReadAtSplit(start,end,end+7,
                                ls,le-1,rs,re,cut,frames-cut,engineRate*ratio,engineRate,reversed,fadeIn,fadeOut));
                        }

        beginTest("Committed tuned Split starts at stable gain while parameter changes remain smoothed");
        for (double rate : {44100.0, 48000.0, 96000.0, 192000.0})
            for (int cut : {1, 16, 63, 128, 255, 511})
                for (float target : {0.125f, 0.5f, 1.0f, 1.5f})
                {
                    constexpr int frames = 512;
                    std::vector<float> whole(frames), split(frames);
                    float originalGain = Gain::initialGain(target, false, true);
                    float leftGain = Gain::initialGain(target, false, true);
                    float rightGain = Gain::initialGain(target, false, true);
                    Gain::gainRamp(originalGain, target, rate, whole.data(), frames);
                    Gain::gainRamp(leftGain, target, rate, split.data(), cut);
                    Gain::gainRamp(rightGain, target, rate, split.data()+cut, frames-cut);
                    expect(whole == split);
                    expect(std::all_of(split.begin(),split.end(),[&](float g){ return g == target; }));
                    expect(Gain::initialGain(target,false,false) == 0.0f);
                    expect(Gain::initialGain(target,true,false) == target);
                    const float next = target * 0.25f;
                    Gain::gainRamp(rightGain,next,rate,split.data(),frames);
                    expect(split.front() < target && split.front() > next);
                    expect(split.back() < split.front() && split.back() >= next);
                    bool monotonic = true;
                    for (int i=1;i<frames;++i)
                        monotonic = monotonic && split[i] <= split[i-1] && split[i] >= next;
                    expect(monotonic);
                }

        beginTest("Explicit source windows never yield zero-sample fragments");
        for (double rate : {44100.0, 48000.0, 96000.0})
            for (bool reversed : {false, true})
                for (int span : {1, 2, 17, 1000})
                {
                    auto clip = makeClip(0.0, double(span)/rate, 100.0/rate,
                        100, 100+span, 0.f, 0.f, rate);
                    clip.sourceTotalSamples = 100+span;
                    clip.reversed = reversed;
                    expect(!ClipSplitCore::splitClip(clip, 0.1/rate).valid);
                    expect(!ClipSplitCore::splitClip(clip, (span-0.1)/rate).valid);
                    if (span > 1)
                    {
                        const auto valid = ClipSplitCore::splitClip(clip, 1.0/rate);
                        expect(valid.valid);
                        if (valid.valid)
                        {
                            expect(valid.left.sourceEndSample > valid.left.sourceStartSample);
                            expect(valid.right.sourceEndSample > valid.right.sourceStartSample);
                            expectEquals((valid.left.sourceEndSample-valid.left.sourceStartSample)
                                + (valid.right.sourceEndSample-valid.right.sourceStartSample),
                                static_cast<int64_t>(span));
                        }
                    }
                }

        beginTest ("three repeated splits preserve original union");
        testRepeatedSplitsUnion();

        beginTest("Split and copy preserve baked stereo, pan and reverse through real audio clip bridge");
        for (bool baked : {false,true})
            for (bool reversed : {false,true})
                for (float pan : {-1.f,-0.5f,0.f,0.5f,1.f})
                {
                    DAW::AudioClip source("source-bridge", "Source");
                    source.setBakedStereoMix(baked);
                    source.setClipPan(pan);
                    source.setReversed(reversed);
                    source.setSourceStartSample(24000);
                    source.setSourceEndSample(120000);
                    auto model = makeClip(2.0,2.0,0.5,24000,120000,0.f,0.f,48000.0);
                    model.sourceTotalSamples = 160000;
                    ClipTimePitchBridgeCore::pullFromAudioClip(model,&source);
                    expect(model.bakedStereoMix == baked && model.reversed == reversed);
                    expectEquals(model.clipPan,pan);
                    const auto split = ClipSplitCore::splitClip(model,3.0);
                    expect(split.valid);
                    if (!split.valid) continue;
                    for (auto piece : {split.left,split.right})
                    {
                        piece.id = juce::Uuid(); // duplicate / paste model copy
                        DAW::AudioClip destination("copy-bridge", "Copy");
                        ClipTimePitchBridgeCore::pushToAudioClip(piece,&destination);
                        expect(destination.hasBakedStereoMix() == baked);
                        expect(destination.isReversed() == reversed);
                        expectEquals(destination.getClipPan(),pan);
                        DAW::AudioClip reopened("reopen-bridge", "Reopened");
                        reopened.restoreState(destination.getState());
                        expect(reopened.hasBakedStereoMix() == baked);
                        expect(reopened.isReversed() == reversed);
                        expectEquals(reopened.getClipPan(),pan);
                    }
                }


        beginTest("Group edits never change a locked clip, including a recently split region");
        auto original = makeClip(2.0, 2.0, 0.5, 24000, 120000, 0.1f, 0.2f, 48000.0);
        original.sourceTotalSamples = 160000;
        const auto pieces = ClipSplitCore::splitClip(original, 3.0);
        expect(pieces.valid);
        if (pieces.valid)
        {
            auto locked = pieces.right;
            locked.locked = true;
            using Kind = ClipGroupEditCore::Kind;
            for (auto kind : {Kind::FadeIn, Kind::FadeOut, Kind::TrimLeft, Kind::TrimRight})
                for (bool stretch : {false, true})
                    for (double delta : {-2.0,-0.1,0.0,0.1,2.0,
                                         std::numeric_limits<double>::quiet_NaN()})
                    {
                        const auto edited = ClipGroupEditCore::apply(locked,kind,delta,stretch);
                        expect(edited.id == locked.id && edited.locked);
                        expect(edited.startTime == locked.startTime && edited.length == locked.length);
                        expect(edited.sourceOffset == locked.sourceOffset
                            && edited.sourceStartSample == locked.sourceStartSample
                            && edited.sourceEndSample == locked.sourceEndSample);
                        expect(edited.fadeInLength == locked.fadeInLength
                            && edited.fadeOutLength == locked.fadeOutLength
                            && edited.timePitch.stretchRatio == locked.timePitch.stretchRatio);
                    }
        }


        beginTest ("reverse split preserves exact high-to-low source traversal");
        for (double rate : {44100.0, 48000.0, 96000.0})
            for (int cut : {1, 17, 64, 257, 511, 999})
            {
                constexpr int64_t first = 100;
                constexpr int64_t count = 1000;
                auto clip = makeClip(0.0, double(count)/rate, double(first)/rate,
                    first, first+count, 0, 0, rate);
                clip.reversed = true;
                clip.sourceTotalSamples = first+count+30;
                const auto split = ClipSplitCore::splitClip(clip, double(cut)/rate);
                expect(split.valid);
                if (!split.valid) continue;
                expect(split.left.reversed && split.right.reversed);
                expectEquals(split.left.sourceEndSample, first+count);
                expectEquals(split.left.sourceStartSample, first+count-cut);
                expectEquals(split.right.sourceEndSample, first+count-cut);
                expectEquals(split.right.sourceStartSample, first);
                bool identical = true;
                for (int64_t i=0;i<count;++i)
                {
                    const auto index = i<cut ? split.left.sourceEndSample-1-i
                        : split.right.sourceEndSample-1-(i-cut);
                    identical = identical && index == first+count-1-i;
                }
                expect(identical, "No reordered, omitted or repeated samples");
            }
        auto invalid = makeClip(0.0, 1.0, 0.0, 0, 48000, 0, 0, 48000);
        invalid.reversed = true;
        expect(!ClipSplitCore::splitClip(invalid, std::numeric_limits<double>::quiet_NaN()).valid);
        expect(!ClipSplitCore::splitClip(invalid, 0.1/48000.0).valid);

    }

private:
    static ArrangementClipModel makeClip (double startTime, double length,
                                          double sourceOffset, int64_t sourceStart,
                                          int64_t sourceEnd,
                                          float fadeIn, float fadeOut,
                                          double sampleRate = 44100.0)
    {
        ArrangementClipModel c;
        c.id = juce::Uuid();
        c.startTime = startTime;
        c.length = length;
        c.sourceOffset = sourceOffset;
        c.sourceStartSample = sourceStart;
        c.sourceEndSample = sourceEnd;
        c.sourceSampleRate = sampleRate;
        c.fadeInLength = fadeIn;
        c.fadeOutLength = fadeOut;
        return c;
    }

    void testSplitAlgebra (double sourceRate, double deviceRate)
    {
        juce::ignoreUnused (deviceRate);
        const int64_t totalSamples = (int64_t) std::round (sourceRate * 4.0);
        auto clip = makeClip (1.0, 2.0, 0.5, 22050, 22050 + (int64_t) std::round (sourceRate * 2.0),
                              0.01f, 0.02f, sourceRate);

        const double splitTime = 2.0;
        auto result = ClipSplitCore::splitClip (clip, splitTime);
        expect (result.valid, "split should be valid");

        expect (result.left.startTime == clip.startTime);
        expectWithinAbsoluteError (result.left.length, 1.0, 1e-9);
        expectWithinAbsoluteError (result.right.length, 1.0, 1e-9);
        expect (result.right.startTime == splitTime);

        const double splitFraction = 0.5;
        const int64_t srcLen = clip.sourceEndSample - clip.sourceStartSample;
        const int64_t expectedLeftEnd = clip.sourceStartSample + (int64_t) std::round (srcLen * splitFraction);
        expectEquals (result.left.sourceEndSample, expectedLeftEnd);
        expectEquals (result.right.sourceStartSample, expectedLeftEnd);
        expectEquals (result.right.sourceEndSample, clip.sourceEndSample);
        expectEquals (result.left.sourceStartSample, clip.sourceStartSample);

        expectWithinAbsoluteError (result.right.sourceOffset,
            clip.sourceOffset + result.left.length, 1e-9);
    }

    void testNonzeroSourceStartAndOffset()
    {
        const double srcRate = 48000.0;
        const int64_t srcStart = 12000;
        const int64_t srcEnd = 12000 + (int64_t) std::round (srcRate * 3.0);
        auto clip = makeClip (0.0, 3.0, 1.5, srcStart, srcEnd, 0.0f, 0.0f, srcRate);

        const double splitTime = 1.5;
        auto result = ClipSplitCore::splitClip (clip, splitTime);
        expect (result.valid);

        expectEquals (result.left.sourceStartSample, srcStart);
        const int64_t srcLen = srcEnd - srcStart;
        const double frac = 0.5;
        const int64_t expectedBoundary = srcStart + (int64_t) std::round (srcLen * frac);
        expectEquals (result.left.sourceEndSample, expectedBoundary);
        expectEquals (result.right.sourceStartSample, expectedBoundary);
        expectEquals (result.right.sourceEndSample, srcEnd);

        expectWithinAbsoluteError (result.right.sourceOffset, 1.5 + 1.5, 1e-9);
    }

    void testBlockSizedInterval()
    {
        const int blockSize = 512;
        const double sr = 44100.0;
        const double blockSec = (double) blockSize / sr;
        const double clipStart = 0.5;
        const double clipLen = blockSec * 4.0;
        const int64_t srcEnd = (int64_t) std::round (sr * clipLen);
        auto clip = makeClip (clipStart, clipLen, 0.0, 0, srcEnd, 0.0f, 0.0f, sr);

        const double splitTime = clipStart + blockSec * 1.5;
        auto result = ClipSplitCore::splitClip (clip, splitTime);
        expect (result.valid);

        expect (result.left.sourceStartSample == 0);
        expect (result.left.sourceEndSample > 0);
        expect (result.right.sourceStartSample == result.left.sourceEndSample);
        expect (result.right.sourceEndSample == srcEnd);
        expect (result.right.sourceEndSample > result.right.sourceStartSample);
    }

    void testTimelineContiguity()
    {
        auto clip = makeClip (0.0, 2.0, 0.0, 0, 88200, 0.0f, 0.0f, 44100.0);
        const double splitTime = 1.25;

        auto result = ClipSplitCore::splitClip (clip, splitTime);
        expect (result.valid);

        expectWithinAbsoluteError (result.left.endTime(), splitTime, 1e-9);
        expect (result.right.startTime == splitTime);

        const double gap = result.right.startTime - result.left.endTime();
        expectWithinAbsoluteError (gap, 0.0, 1e-9);
    }

    void testSourceContiguity()
    {
        auto clip = makeClip (0.0, 2.0, 0.0, 0, 88200, 0.0f, 0.0f, 44100.0);
        auto result = ClipSplitCore::splitClip (clip, 1.0);
        expect (result.valid);

        expectEquals (result.right.sourceStartSample, result.left.sourceEndSample);
        expect (result.left.sourceEndSample > result.left.sourceStartSample);
        expect (result.right.sourceEndSample > result.right.sourceStartSample);
    }

    void testFadePreservation()
    {
        auto clip = makeClip (0.0, 2.0, 0.0, 0, 88200, 0.05f, 0.1f, 44100.0);
        auto result = ClipSplitCore::splitClip (clip, 1.0);
        expect (result.valid);

        expectWithinAbsoluteError (result.left.fadeInLength, 0.05f, 1e-6f);
        expectWithinAbsoluteError (result.left.fadeOutLength, 0.0f, 1e-6f);
        expectWithinAbsoluteError (result.right.fadeInLength, 0.0f, 1e-6f);
        expectWithinAbsoluteError (result.right.fadeOutLength, 0.1f, 1e-6f);
    }

    void testTimePitchInheritance()
    {
        auto clip = makeClip (0.0, 2.0, 0.0, 0, 88200, 0.0f, 0.0f, 44100.0);
        clip.timePitch.pitchSemitones = 3.0;
        clip.timePitch.stretchRatio = 1.5;
        clip.timePitch.formantSemitones = -2.0;
        clip.timePitch.mode = TimePitchMode::Vocal;
        clip.timePitch.preserveFormants = true;

        auto result = ClipSplitCore::splitClip (clip, 1.0);
        expect (result.valid);

        expectWithinAbsoluteError (result.left.timePitch.pitchSemitones, 3.0, 1e-9);
        expectWithinAbsoluteError (result.left.timePitch.stretchRatio, 1.5, 1e-9);
        expect (result.left.timePitch.mode == TimePitchMode::Vocal);
        expect (result.left.timePitch.preserveFormants == true);

        expectWithinAbsoluteError (result.right.timePitch.pitchSemitones, 3.0, 1e-9);
        expectWithinAbsoluteError (result.right.timePitch.stretchRatio, 1.5, 1e-9);
        expect (result.right.timePitch.mode == TimePitchMode::Vocal);
        expect (result.right.timePitch.preserveFormants == true);
    }

    void testInvalidSplitsRejected()
    {
        auto clip = makeClip (1.0, 2.0, 0.0, 0, 88200, 0.0f, 0.0f, 44100.0);

        auto before = ClipSplitCore::splitClip (clip, 0.5);
        expect (! before.valid, "split before clip start should be rejected");

        auto after = ClipSplitCore::splitClip (clip, 4.0);
        expect (! after.valid, "split after clip end should be rejected");

        auto atStart = ClipSplitCore::splitClip (clip, 1.0);
        expect (! atStart.valid, "split at exact start should be rejected");

        auto atEnd = ClipSplitCore::splitClip (clip, 3.0);
        expect (! atEnd.valid, "split at exact end should be rejected");
    }

    void testRepeatedSplitsUnion()
    {
        auto clip = makeClip (0.0, 2.0, 0.0, 0, 88200, 0.0f, 0.0f, 44100.0);

        auto r1 = ClipSplitCore::splitClip (clip, 0.75);
        expect (r1.valid);

        auto r2 = ClipSplitCore::splitClip (r1.left, 0.375);
        expect (r2.valid);

        auto r3 = ClipSplitCore::splitClip (r1.right, 1.5);
        expect (r3.valid);

        const int64_t unionStart = r2.left.sourceStartSample;
        const int64_t unionEnd = r3.right.sourceEndSample;
        expect (unionEnd > unionStart);

        const double totalLength = r2.left.length + r2.right.length + r3.left.length + r3.right.length;
        expectWithinAbsoluteError (totalLength, clip.length, 1e-6);

        const double totalVisualStart = r2.left.startTime;
        const double totalVisualEnd = r3.right.endTime();
        expectWithinAbsoluteError (totalVisualEnd - totalVisualStart, clip.length, 1e-6);
    }
};

static ClipSplitCoreTests clipSplitCoreTests;
