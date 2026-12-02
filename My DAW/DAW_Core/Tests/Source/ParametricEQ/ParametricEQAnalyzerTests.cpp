#include "ParametricEQTestUtils.h"
#include "../../../Source/ParametricEQCore/ParametricEQProcessor.h"

#include <array>
#include <cmath>

namespace
{

using namespace APEX::ParametricEQ;
using APEX::Analysis::SpectrumAnalyzerCore;
using APEX::Analysis::SpectrumTapMode;

constexpr std::array<double, 6> kRates {
    44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0
};

void setUnitsForAnalyzerTest (Processor& processor, int index, float units)
{
    auto* parameter = processor.getParametricEQParameter (index);
    parameter->setValue (parameter->toNormalised (units));
}

void fillBinSine (juce::AudioBuffer<float>& buffer, int& samplePosition,
                  double sampleRate, int fftBin, float leftGain = 1.0f,
                  float rightGain = 1.0f, float amplitude = 0.5f)
{
    const double frequency = sampleRate * fftBin / SpectrumAnalyzerCore::kFftSize;
    for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
    {
        const auto value = static_cast<float> (amplitude * std::sin (
            2.0 * juce::MathConstants<double>::pi * frequency
            * samplePosition++ / sampleRate));
        buffer.setSample (0, sample, value * leftGain);
        if (buffer.getNumChannels() > 1)
            buffer.setSample (1, sample, value * rightGain);
    }
}

void feedTone (Processor& processor, juce::AudioBuffer<float>& buffer,
               juce::MidiBuffer& midi, int& samplePosition,
               double sampleRate, int fftBin, float leftGain = 1.0f,
               float rightGain = 1.0f, int blocks = 12)
{
    for (int block = 0; block < blocks; ++block)
    {
        fillBinSine (buffer, samplePosition, sampleRate, fftBin,
                     leftGain, rightGain);
        processor.processBlock (buffer, midi);
    }
}

} // namespace

class ParametricEQAnalyzerTests final : public juce::UnitTest
{
public:
    ParametricEQAnalyzerTests()
        : UnitTest ("ParametricEQ.Analyzer", "APEX.ParametricEQ") {}

    void runTest() override
    {
        testClosedIsDormant();
        testStereoPowerSemanticsAcrossRates();
        testBothMeasuresTransferAcrossRates();
        testObservationalAndRealtimeSafe();
        testPublicationAndModeEpochs();
        testSnapshotPinningAndFreshRecovery();
        testOverlappingWindowCadence();
        testPackedStereoMatchesIndependentTransforms();
        testPackedVariableWindowContinuity();
    }

private:
    void testPackedVariableWindowContinuity()
    {
        beginTest ("packed FFT retains the newest complete PCM window across variable bursts");
        constexpr int n = SpectrumAnalyzerCore::kFftSize;
        constexpr double rate = 48000.0;
        auto packed = std::make_unique<SpectrumAnalyzerCore> ("Packed overlap", 768);
        auto reference = std::make_unique<SpectrumAnalyzerCore> ("Independent window", n);
        packed->prepare (rate);
        packed->setTapMode (SpectrumTapMode::Pre);
        juce::AudioBuffer<float> history (2, n);
        std::array<float, SpectrumAnalyzerCore::kSpectrumBins> previous {};
        int position = 0, index = -1;
        const auto sampleAt = [n] (int p, int channel)
        {
            const double phase = 2.0 * juce::MathConstants<double>::pi * p / n;
            const double envelope = 0.15 + 0.10 * std::sin (phase * 0.13);
            return static_cast<float> (envelope * std::sin (phase * (channel == 0 ? 85.0 : 311.0))
                + 0.07 * std::cos (phase * (channel == 0 ? 71.3 : 199.7)));
        };
        // Includes exact hops, larger bursts, partial accumulator eviction,
        // and an entire replacement of the worker's bounded accumulator.
        for (const int count : { n, 768, 1024, 1536, 6144, 8192, 768, 2048 })
        {
            juce::AudioBuffer<float> burst (2, count);
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < count; ++i)
                    burst.setSample (channel, i, sampleAt (position + i, channel));
            position += count;
            packed->pushPre (burst, 2, count);
            const int next = packed->waitForSnapshot (index, 3000);
            expect (next >= 0 && next > index);
            if (next < 0) break;

            reference->setTapMode (SpectrumTapMode::Closed);
            reference->prepare (rate);
            reference->setTapMode (SpectrumTapMode::Pre);
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < n; ++i)
                    history.setSample (channel, i, sampleAt (position - n + i, channel));
            reference->pushPre (history, 2, n);
            expect (reference->waitForSnapshot (-1, 3000) >= 0);
            {
                const auto a = reference->acquireSnapshot();
                const auto b = packed->acquireSnapshot();
                expect (a.isValid() && b.isValid());
                if (! a.isValid() || ! b.isValid()) break;
                for (int bin : { 0, 71, 72, 84, 85, 86, 199, 200, 310, 311, 312, 2048 })
                {
                    const auto k = static_cast<std::size_t> (bin);
                    const float raw = a.preDb()[bin];
                    const float blend = raw > previous[k] ? 0.70f : 0.28f;
                    const float expected = index < 0 ? raw : previous[k] * (1.0f - blend) + raw * blend;
                    const float measured = b.preDb()[bin];
                    // Independent transforms differ by float round-off at
                    // the noise floor. Compare audible bins directly.
                    if (expected > -95.0f)
                        expectWithinAbsoluteError (measured, expected, 0.15f);
                    else
                        expect (measured <= -94.85f);
                    // Anchor the next step to actual prior display history.
                    previous[k] = measured;
                }
            }
            index = next;
        }
        reference->setTapMode (SpectrumTapMode::Closed);
        packed->setTapMode (SpectrumTapMode::Closed);
    }

    void testPackedStereoMatchesIndependentTransforms()
    {
        beginTest ("packed stereo FFT matches independent transforms across all measured bins");
        constexpr int n = SpectrumAnalyzerCore::kFftSize;
        // One exact window per case prevents different hop/envelope histories
        // from obscuring a direct comparison of the underlying transforms.
        auto reference = std::make_unique<SpectrumAnalyzerCore> ("Independent FFT reference", n);
        auto packed = std::make_unique<SpectrumAnalyzerCore> ("Packed stereo FFT", 768);
        juce::AudioBuffer<float> pcm (2, n);
        for (const auto rate : kRates)
        {
            for (int scenario = 0; scenario < 5; ++scenario)
            {
                reference->setTapMode (SpectrumTapMode::Closed);
                packed->setTapMode (SpectrumTapMode::Closed);
                reference->prepare (rate);
                packed->prepare (rate);
                reference->setTapMode (SpectrumTapMode::Both);
                packed->setTapMode (SpectrumTapMode::Both);
                std::uint32_t seed = 0x12345678u;
                const auto noise = [&seed]()
                {
                    seed = seed * 1664525u + 1013904223u;
                    return static_cast<double> (seed >> 8) / 8388608.0 - 1.0;
                };
                for (int i = 0; i < n; ++i)
                {
                    const auto phase = 2.0 * juce::MathConstants<double>::pi * 85.0 * i / n;
                    const auto tone = 0.3 * std::sin (phase);
                    const auto other = 0.17 * std::cos (2.0 * juce::MathConstants<double>::pi * 997.0 * i / n);
                    double left = tone, right = tone;
                    if (scenario == 1) right = -tone;
                    if (scenario == 2) right = 0.0;
                    if (scenario == 3) { left += 0.05 * noise(); right = other + 0.05 * noise(); }
                    if (scenario == 4) { left = 0.1 + 0.2 * (i % 2 ? -1.0 : 1.0); right = 0.1 * std::cos (phase); }
                    pcm.setSample (0, i, static_cast<float> (left));
                    pcm.setSample (1, i, static_cast<float> (right));
                }
                reference->pushPre (pcm, 2, n);
                reference->pushPost (pcm, 2, n);
                packed->pushPre (pcm, 2, n);
                packed->pushPost (pcm, 2, n);
                expect (reference->waitForSnapshot (-1, 3000) >= 0);
                expect (packed->waitForSnapshot (-1, 3000) >= 0);
                {
                    const auto a = reference->acquireSnapshot();
                    const auto b = packed->acquireSnapshot();
                    expect (a.isValid() && b.isValid());
                    if (! a.isValid() || ! b.isValid()) continue;
                    expect (a.preActive() && a.postActive() && b.preActive() && b.postActive());
                    for (int bin = 0; bin < SpectrumAnalyzerCore::kSpectrumBins; ++bin)
                    {
                        for (bool post : { false, true })
                        {
                            const float expected = post ? a.postDb()[bin] : a.preDb()[bin];
                            const float actual = post ? b.postDb()[bin] : b.preDb()[bin];
                            expect (std::isfinite (actual));
                            // Float FFT round-off is most visible near the
                            // numerical floor; preserve all meaningful bins.
                            if (expected > -95.0f)
                                expectWithinAbsoluteError (actual, expected, 0.12f);
                            else
                                expect (actual <= -94.88f);
                        }
                    }
                }
            }
        }
        reference->setTapMode (SpectrumTapMode::Closed);
        packed->setTapMode (SpectrumTapMode::Closed);
    }

    void testOverlappingWindowCadence()
    {
        beginTest ("Prism publishes new measured FFT frames after 768 fresh samples, not 4096");
        for (double rate : { 44100.0, 48000.0 })
        {
            auto processor = std::make_unique<Processor>();
            processor->prepareToPlay (rate, 256);
            processor->setAnalyzerMode (SpectrumTapMode::Both);
            juce::AudioBuffer<float> block (2, 256);
            juce::MidiBuffer midi;
            int position = 0;
            feedTone (*processor, block, midi, position, rate, 85, 1.0f, 1.0f, 16);
            auto index = processor->getAnalyzer().waitForSnapshot (-1, 3000);
            expect (index >= 0);
            if (index < 0) continue;
            for (int i = 0; i < 4; ++i)
            {
                feedTone (*processor, block, midi, position, rate, 85, 1.0f, 1.0f, 3);
                const int next = processor->getAnalyzer().waitForSnapshot (index, 1000);
                expect (next > index, "fresh overlapped measurement must publish");
                if (next < 0) break;
                index = next;
                auto frame = processor->getAnalyzer().acquireSnapshot();
                expect (frame.isValid() && frame.preActive() && frame.postActive());
                if (frame.isValid())
                    expectWithinAbsoluteError (frame.preDb()[85], -6.0206f, 0.35f);
            }
            expectEquals (processor->getAnalyzer().waitForSnapshot (index, 100), -1,
                          "no new measurement without fresh PCM");
            processor->setAnalyzerMode (SpectrumTapMode::Closed);
        }
    }

    void testClosedIsDormant()
    {
        beginTest ("closed default is dormant and performs no callback capture");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        processor.prepareToPlay (48000.0, 512);
        expect (processor.getAnalyzerMode() == SpectrumTapMode::Closed);
        expect (! processor.getAnalyzer().isWorkerRunning());

        juce::AudioBuffer<float> buffer (2, 512);
        ParametricEQTest::fillDeterministic (buffer);
        juce::MidiBuffer midi;
        processor.processBlock (buffer, midi);
        expectEquals (processor.getAnalyzer().prePushCount(), 0);
        expectEquals (processor.getAnalyzer().postPushCount(), 0);
        expect (! processor.getAnalyzer().acquireSnapshot().isValid());
        expectEquals (processor.getAnalyzer().waitForSnapshot (-1, 20), -1);
    }

    float measurePreLevel (double sampleRate, float leftGain, float rightGain)
    {
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        processor.prepareToPlay (sampleRate, 512);
        processor.setAnalyzerMode (SpectrumTapMode::Pre);

        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        int position = 0;
        feedTone (processor, buffer, midi, position, sampleRate, 85,
                  leftGain, rightGain, 16);

        const int waited = processor.getAnalyzer().waitForSnapshot (-1, 3000);
        expect (waited > 0, "worker must publish a spectrum");
        float level = -140.0f;
        {
            auto snapshot = processor.getAnalyzer().acquireSnapshot();
            expect (snapshot.isValid());
            if (snapshot.isValid())
            {
                expect (snapshot.index() >= waited,
                        "wait-visible sequence must have a published slot");
                level = snapshot.preDb()[85];
            }
        }
        processor.setAnalyzerMode (SpectrumTapMode::Closed);
        return level;
    }

    void testStereoPowerSemanticsAcrossRates()
    {
        beginTest ("stereo spectra use equal-power energy across six rates");
        for (const auto rate : kRates)
        {
            const auto inPhase = measurePreLevel (rate, 1.0f, 1.0f);
            const auto antiPhase = measurePreLevel (rate, 1.0f, -1.0f);
            const auto leftOnly = measurePreLevel (rate, 1.0f, 0.0f);
            const auto rightOnly = measurePreLevel (rate, 0.0f, 1.0f);
            const auto suffix = " @ " + juce::String (rate, 0) + " Hz";

            expectWithinAbsoluteError (inPhase, -6.0206f, 0.35f,
                                       "in-phase calibration" + suffix);
            expectWithinAbsoluteError (antiPhase, inPhase, 0.05f,
                                       "anti-phase must not cancel" + suffix);
            expectWithinAbsoluteError (leftOnly, rightOnly, 0.05f,
                                       "left/right symmetry" + suffix);
            expectWithinAbsoluteError (inPhase - leftOnly, 3.0103f, 0.08f,
                                       "single-channel power delta" + suffix);
        }
    }

    void testBothMeasuresTransferAcrossRates()
    {
        beginTest ("PRE/POST spectra measure the true +6 dB transfer at six rates");
        for (const auto rate : kRates)
        {
            auto processorStorage = std::make_unique<Processor>();
            auto& processor = *processorStorage;
            setUnitsForAnalyzerTest (processor, parameterIndex (
                0, BandParameterOffset::Enabled), 1.0f);
            setUnitsForAnalyzerTest (processor, parameterIndex (
                0, BandParameterOffset::Frequency), static_cast<float> (
                    rate * 85.0 / SpectrumAnalyzerCore::kFftSize));
            setUnitsForAnalyzerTest (processor, parameterIndex (
                0, BandParameterOffset::Gain), 6.0f);
            setUnitsForAnalyzerTest (processor, parameterIndex (
                0, BandParameterOffset::Q), 4.0f);
            processor.prepareToPlay (rate, 512);
            processor.setAnalyzerMode (SpectrumTapMode::Both);

            juce::AudioBuffer<float> buffer (2, 512);
            juce::MidiBuffer midi;
            int position = 0;
            feedTone (processor, buffer, midi, position, rate, 85,
                      1.0f, 1.0f, 16);

            const int waited = processor.getAnalyzer().waitForSnapshot (-1, 3000);
            expect (waited > 0, "worker must publish @ "
                                     + juce::String (rate, 0));
            {
                auto snapshot = processor.getAnalyzer().acquireSnapshot();
                expect (snapshot.isValid());
                if (snapshot.isValid())
                {
                    expect (snapshot.preActive() && snapshot.postActive());
                    expectWithinAbsoluteError (snapshot.sampleRate(),
                                               static_cast<float> (rate), 0.01f);
                    expectWithinAbsoluteError (snapshot.preDb()[85],
                                               -6.0206f, 0.5f);
                    expectWithinAbsoluteError (snapshot.postDb()[85]
                                                   - snapshot.preDb()[85],
                                               6.0f, 0.75f);
                }
            }
            processor.setAnalyzerMode (SpectrumTapMode::Closed);
        }
    }

    void testObservationalAndRealtimeSafe()
    {
        beginTest ("all analyzer modes are observational and allocation-free");
        for (const auto rate : kRates)
        {
            for (const auto mode : { SpectrumTapMode::Pre,
                                     SpectrumTapMode::Post,
                                     SpectrumTapMode::Both })
            {
                auto closedStorage = std::make_unique<Processor>();
                auto openStorage = std::make_unique<Processor>();
                auto& closed = *closedStorage;
                auto& open = *openStorage;
                closed.prepareToPlay (rate, 128);
                open.prepareToPlay (rate, 128);
                open.setAnalyzerMode (mode);

                juce::AudioBuffer<float> a (2, 8193);
                juce::AudioBuffer<float> b (2, 8193);
                juce::MidiBuffer midi;
                ParametricEQTest::fillDeterministic (
                    a, 0x10203040u + static_cast<std::uint32_t> (rate));
                b.makeCopyOf (a);
                closed.processBlock (a, midi);
                {
                    juce::UnitTestAllocationChecker checker (*this);
                    open.processBlock (b, midi);
                }
                expect (ParametricEQTest::bitEqual (a, b),
                        "analyzer changed audio @ " + juce::String (rate, 0));
                open.setAnalyzerMode (SpectrumTapMode::Closed);
            }
        }
    }

    void testPublicationAndModeEpochs()
    {
        beginTest ("publication is correlated and every mode change starts a fresh epoch");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        processor.prepareToPlay (48000.0, 512);
        processor.setAnalyzerMode (SpectrumTapMode::Pre);

        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        int position = 0;
        feedTone (processor, buffer, midi, position, 48000.0, 43,
                  1.0f, 1.0f, 12);
        const int first = processor.getAnalyzer().waitForSnapshot (-1, 3000);
        expect (first > 0);
        {
            auto snapshot = processor.getAnalyzer().acquireSnapshot();
            expect (snapshot.isValid() && snapshot.index() >= first);
            expect (snapshot.isValid() && snapshot.preActive()
                    && ! snapshot.postActive());
        }

        processor.setAnalyzerMode (SpectrumTapMode::Both);
        expect (! processor.getAnalyzer().acquireSnapshot().isValid(),
                "mode boundary must invalidate the old frame immediately");
        feedTone (processor, buffer, midi, position, 48000.0, 86,
                  1.0f, -1.0f, 12);
        const int second = processor.getAnalyzer().waitForSnapshot (first, 3000);
        expect (second > first);
        {
            auto snapshot = processor.getAnalyzer().acquireSnapshot();
            expect (snapshot.isValid() && snapshot.index() >= second);
            if (snapshot.isValid())
            {
                expect (snapshot.preActive() && snapshot.postActive());
                expect (snapshot.discontinuous(),
                        "first frame in a new mode epoch must mark discontinuity");
            }
        }

        processor.getAnalyzer().signalDiscontinuity();
        juce::Thread::sleep (60);
        expect (! processor.getAnalyzer().acquireSnapshot().isValid(),
                "explicit discontinuity must invalidate old analysis");
        feedTone (processor, buffer, midi, position, 48000.0, 120,
                  1.0f, 0.0f, 12);
        const int third = processor.getAnalyzer().waitForSnapshot (second, 3000);
        expect (third > second);
        {
            auto snapshot = processor.getAnalyzer().acquireSnapshot();
            expect (snapshot.isValid());
            if (snapshot.isValid())
                expect (snapshot.discontinuous());
        }

        processor.setAnalyzerMode (SpectrumTapMode::Closed);
        expect (! processor.getAnalyzer().isWorkerRunning());
        expect (! processor.getAnalyzer().acquireSnapshot().isValid());
        expectEquals (processor.getAnalyzer().waitForSnapshot (-1, 30), -1,
                      "closed analyzer must not report an old completion");
    }

    void testSnapshotPinningAndFreshRecovery()
    {
        beginTest ("pinned slots stay immutable while analysis advances and recovers fresh");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        processor.prepareToPlay (48000.0, 512);
        processor.setAnalyzerMode (SpectrumTapMode::Pre);

        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        int position = 0;

        feedTone (processor, buffer, midi, position, 48000.0, 31,
                  1.0f, 1.0f, 10);
        expect (processor.getAnalyzer().waitForSnapshot (-1, 3000) > 0);
        auto first = processor.getAnalyzer().acquireSnapshot();
        expect (first.isValid());
        const float firstValue = first.isValid() ? first.preDb()[31] : 0.0f;

        const int firstIndex = first.isValid() ? first.index() : -1;
        feedTone (processor, buffer, midi, position, 48000.0, 47,
                  1.0f, 1.0f, 10);
        expect (processor.getAnalyzer().waitForSnapshot (firstIndex, 3000)
                > firstIndex);
        auto second = processor.getAnalyzer().acquireSnapshot();
        expect (second.isValid());

        const int secondIndex = second.isValid() ? second.index() : firstIndex;
        feedTone (processor, buffer, midi, position, 48000.0, 63,
                  1.0f, 1.0f, 10);
        expect (processor.getAnalyzer().waitForSnapshot (secondIndex, 3000)
                > secondIndex);
        auto third = processor.getAnalyzer().acquireSnapshot();
        expect (third.isValid());
        const int thirdIndex = third.isValid() ? third.index() : secondIndex;

        feedTone (processor, buffer, midi, position, 48000.0, 95,
                  1.0f, 1.0f, 12);
        juce::Thread::sleep (80);
        expect (processor.getAnalyzer().snapshotDropCount() > 0,
                "all pinned slots must drop publication, not stall analysis");
        if (first.isValid())
            expectEquals (first.preDb()[31], firstValue,
                          "worker overwrote a pinned immutable frame");

        first = {};
        feedTone (processor, buffer, midi, position, 48000.0, 127,
                  1.0f, -1.0f, 12);
        const int recovered = processor.getAnalyzer().waitForSnapshot (
            thirdIndex, 3000);
        expect (recovered > thirdIndex,
                "publication must resume after one slot is released");
        {
            auto latest = processor.getAnalyzer().acquireSnapshot();
            expect (latest.isValid() && latest.index() >= recovered);
            if (latest.isValid())
                expect (latest.preDb()[127] > latest.preDb()[31] + 20.0f,
                        "recovered frame must represent the newest tone");
        }

        processor.setAnalyzerMode (SpectrumTapMode::Closed);
    }
};

static ParametricEQAnalyzerTests parametricEQAnalyzerTests;
