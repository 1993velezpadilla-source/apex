// C++17 standalone. Link JUCE audio_basics and core with the APEX JuceHeader.
// No GUI, host, device, audio files or platform-specific APIs are needed.
#include "../../Source/G10Core/G10AnalogEngineCore.h"
#include "../../Source/G10Core/G10MiniEqCore.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
using namespace APEX::G10;
constexpr int sizes[] { 1, 16, 32, 64, 128, 240, 256, 480, 512, 1024, 2048 };
constexpr int capacity = 2048;
unsigned checks = 0;

// Compare the optimized per-block band selection with a scalar reference
// which advances every smoother and applies every band on every sample.
bool checkBands (double rate)
{
    G10CurveEngineCore eq;
    eq.prepare (rate, capacity, 2);
    G10BandEngine reference[kNumBands];
    for (int b = 0; b < kNumBands; ++b)
        reference[b].prepare (static_cast<G10CurveFamily> (b), (float) rate);
    const auto c = (float) (1.0 - std::exp (-1.0 / (rate * 0.020)));
    juce::AudioBuffer<float> signal (2, capacity);
    for (int block = 0; block < 66; ++block)
    {
        const int n = sizes[block % 11];
        // Start from a flat curve, cross zero, move every family and return to rest.
        const int band = (block / 3) % kNumBands;
        const float db = block < 30 ? (block % 3 == 0 ? 6.0f : -7.0f) : 0.0f;
        eq.setBandTargetGainDb (band, db);
        reference[band].setTargetGainDb (db);
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < n; ++s)
                signal.setSample (ch, s, ch == 0 ? (s % 31) * .002f : (s % 53) * -.003f);
        eq.processBlock (signal.getArrayOfWritePointers(), 2, n);
        for (int s = 0; s < n; ++s)
        {
            for (auto& section : reference) section.advanceSmoothing (c);
            for (int ch = 0; ch < 2; ++ch)
            {
                float x = ch == 0 ? (s % 31) * .002f : (s % 53) * -.003f;
                for (auto& section : reference) x = section.applyShaping (x, ch);
                if (std::abs (x) < 1.0e-30f) x = 0.0f;
                if (signal.getSample (ch, s) != x) return false;
                ++checks;
            }
        }
    }
    return true;
}

// Stereo coefficient reuse must never copy delay cells. Exercise the analog
// trim/bypass transitions as well as the three bells and both cut filters.
bool checkChannels (double rate, int factor)
{
    G10AnalogChainCore chain[3];
    G10MiniEqCore mini[3];
    juce::AudioBuffer<float> audio[3];
    for (int i = 0; i < 3; ++i)
    {
        const int channels = i == 0 ? 2 : 1;
        chain[i].prepare (rate, capacity, channels, factor);
        mini[i].prepare (rate, channels);
        audio[i].setSize (channels, capacity);
    }
    for (int block = 0; block < 44; ++block)
    {
        const int n = sizes[block % 11];
        G10MiniEqCore::Targets settings;
        settings.hpfNorm = block < 11 ? 0.f : .08f + .002f * block;
        settings.lpfNorm = 1.f - .003f * block;
        settings.bypass = block >= 15 && block < 22;
        for (int b = 0; b < G10MiniEqCore::kMaxBells; ++b)
        {
            auto& bell = settings.bell[b];
            bell.enabled = true;
            bell.bypassed = (block + b) % 4 == 0;
            bell.gainDb = (float) (block % 11 - 5);
            bell.freqNorm = .3f + .16f * b + .002f * block;
            bell.qNorm = .3f + .005f * block;
        }
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < n; ++s)
            {
                const float v = ch == 0 ? .1f * std::sin (.17f * s) : -.05f * std::cos (.34f * s);
                audio[0].setSample (ch, s, v);
                audio[ch + 1].setSample (0, s, v);
            }
        for (int i = 0; i < 3; ++i)
        {
            chain[i].setBandTargetGainDb (block % kNumBands, block % 2 ? -4.f : 5.f);
            chain[i].setBypassTarget (settings.bypass);
            chain[i].setInputTargetDb (block >= 11 && block < 26 ? -2.f : 0.f);
            chain[i].setOutputTargetDb (block >= 11 && block < 26 ? 1.f : 0.f);
            chain[i].processBlock (audio[i], audio[i].getNumChannels(), n);
            mini[i].processBlock (audio[i].getArrayOfWritePointers(), n, settings);
        }
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < n; ++s)
            {
                const auto v = audio[0].getSample (ch, s);
                if (! std::isfinite (v) || audio[ch + 1].getSample (0, s) != v) return false;
                ++checks;
            }
    }
    return true;
}

// The two identical channels must keep independent histories from the very
// first different sample onward, even when all future inputs match again.
bool checkDualMono (double rate, int factor)
{
    G10AnalogChainCore stereo, left, right;
    juce::AudioBuffer<float> pair (2, capacity), mono (2, capacity);
    float* rightData = mono.getWritePointer (1);
    juce::AudioBuffer<float> rightView (&rightData, 1, capacity);
    for (int block = 0; block < 55; ++block)
    {
        const int n = sizes[block % 11];
        for (auto* chain : { &stereo, &left, &right })
        {
            // Re-prepare with live AA history. Only reset clears all delays.
            if (block == 0 || block == 17)
                chain->prepare (rate, capacity, chain == &stereo ? 2 : 1, factor);
            if (block == 22)
                chain->reset();
            chain->setBandTargetGainDb (block % kNumBands, block % 2 ? 6.f : -4.f);
            chain->setInputTargetDb (block >= 22 ? -2.f : 0.f);
            chain->setOutputTargetDb (block >= 22 ? 1.f : 0.f);
            chain->setBypassTarget (block >= 38 && block < 42);
        }
        for (int i = 0; i < n; ++i)
        {
            const float x = 0.2f * std::sin (.04f * i);
            const bool split = (block == 15 && i == n - 1) || (block == 33 && i == 0);
            pair.setSample (0, i, x);
            pair.setSample (1, i, split ? -.31f : x);
        }
        for (int ch = 0; ch < 2; ++ch)
            mono.copyFrom (ch, 0, pair, ch, 0, n);
        stereo.processBlock (pair, 2, n);
        left.processBlock (mono, 1, n);
        right.processBlock (rightView, 1, n);
        for (int ch = 0; ch < 2; ++ch)
        {
            if (std::memcmp (pair.getReadPointer (ch), mono.getReadPointer (ch), n * sizeof (float)) != 0)
                return false;
            checks += n;
        }
    }
    return true;
}
}

int main()
{
    for (double rate : { 44100., 48000., 96000., 192000. })
        if (! checkBands (rate) || ! checkChannels (rate, 2) || ! checkChannels (rate, 4)
            || ! checkDualMono (rate, 2) || ! checkDualMono (rate, 4))
        {
            std::fprintf (stderr, "G10 mismatch at %.0f Hz after %u checks\n", rate, checks);
            return 1;
        }
    std::printf ("G10 moving bands and independent channel history passed %u checks\n", checks);
}
