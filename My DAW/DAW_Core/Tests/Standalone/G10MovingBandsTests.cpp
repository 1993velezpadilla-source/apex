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

// Force the long-block settled path, then alternate tiny and large blocks.
// A delayed section or missing state write-back will corrupt the next call.
bool checkSettledCascade (double rate)
{
    G10CurveEngineCore a, b;
    constexpr int blocks[] { 127, 128, 129, 1, 192, 256, 448, 512, 1023, 2048 };
    constexpr float db[] { -9.f, .6f, 1.f, 0.f, 0.f, 0.f, 3.f, 8.f, 6.f, 9.f };
    float x[2][capacity], y[2][capacity];
    float* both[] { x[0], x[1] };
    for (auto* eq : { &a, &b })
    {
        eq->prepare (rate * 2, capacity, 2);
        for (int i = 0; i < kNumBands; ++i)
            eq->setBandTargetGainDb (i, db[i]);
        eq->reset();
    }
    for (int pass = 0; pass < 4; ++pass)
    {
        if (pass == 1 || pass == 3)
            for (auto* eq : { &a, &b })
                eq->setBandTargetGainDb (pass == 1 ? 1 : 6, pass == 1 ? -4.f : 0.f);
        if (pass == 2)
            for (auto* eq : { &a, &b }) eq->reset();
        for (const auto n : blocks)
        {
            for (int i = 0; i < n; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    x[ch][i] = y[ch][i] = (float) ((i * (ch + 13)) % 91 - 45) * .004f;
            a.processBlock (both, 2, n);
            for (int at = 0; at < n; at += 31)
            {
                float* slice[] { y[0] + at, y[1] + at };
                b.processBlock (slice, 2, juce::jmin (31, n - at));
            }
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    if (! std::isfinite (x[ch][i]) || x[ch][i] != y[ch][i]) return false;
                    ++checks;
                }
        }
    }
    return true;
}

// An incoming mono view can be narrower than the prepared stereo bus. Keep
// the missing right history intact, including after a control move.
bool checkNarrowView (double rate)
{
    G10MiniEqCore stereo, left, right;
    stereo.prepare (rate, 2);
    left.prepare (rate, 1);
    right.prepare (rate, 1);
    G10MiniEqCore::Targets shape;
    shape.hpfNorm = .19f;
    shape.bell[0].enabled = true;
    shape.bell[0].gainDb = 7.5f;
    shape.bell[0].freqNorm = .71f;
    shape.bell[0].qNorm = .4f;
    constexpr int n = 512;
    float x[2][n], y[2][n];
    for (int block = 0; block < 120; ++block)
    {
        const bool mono = block == 62 || block == 64;
        if (block == 62) shape.bell[0].gainDb = -3.f;
        for (int i = 0; i < n; ++i)
        {
            const float input = .1f * std::sin (.05f * i);
            x[0][i] = y[0][i] = input;
            x[1][i] = y[1][i] = block == 60 && i == n - 1 ? -.37f : input;
        }
        float* channels[] { x[0], mono ? nullptr : x[1] };
        stereo.processBlock (channels, n, shape, mono ? 1 : 2);
        for (int ch = 0; ch < 2; ++ch)
        {
            // The mono reference follows the shared ramps only for the left channel
            // after the layout change. An absent right buffer must be untouched.
            float* d = y[ch];
            auto& engine = ch == 0 ? left : right;
            if (ch == 0 || ! mono)
                engine.processBlock (&d, n, shape);
            if (ch == 0 || block < 62 || mono)
            {
                if (std::memcmp (d, x[ch], sizeof (y[ch])) != 0) return false;
                checks += n;
            }
            else
                for (float sample : x[ch]) if (! std::isfinite (sample)) return false;
        }
    }
    return true;
}

#if defined(APEX_LITE) && APEX_LITE
// Reopening after all stages leave must start at the same point regardless
// of how many samples remained in the block at the end of the fade.
bool checkReentry (double rate)
{
    G10MiniEqCore whole, split;
    whole.prepare (rate, 1);
    split.prepare (rate, 1);
    G10MiniEqCore::Targets t;
    constexpr int n = 1024;
    float a[n], b[n];
    const int span = (int) (rate / (n * 5)) + 2;
    for (int k = 0; k < 3 * span; ++k)
    {
        t.hpfNorm = k < span ? .21f : k < 2 * span ? 0.f : .3f;
        for (int i = 0; i < n; ++i)
            a[i] = b[i] = .2f * std::sin (.027f * (i + k * n));
        float* p = a;
        whole.processBlock (&p, n, t);
        for (int i = 0; i < n; ++i)
        {
            float* q = b + i;
            split.processBlock (&q, 1, t);
            if (! std::isfinite (a[i]) || a[i] != b[i]) return false;
            ++checks;
        }
    }
    return true;
}

// Enabling the low-pass must not temporarily bypass the earlier high-pass.
// Drive the high-pass to rest with DC, then perform both LPF transitions.
bool checkLowPassRamp (double rate)
{
    G10MiniEqCore mini;
    mini.prepare (rate, 1);
    G10MiniEqCore::Targets setting;
    setting.hpfNorm = G10MiniEqCore::hpfNormFromHz (175.f);
    float data[256];
    float* mono = data;
    const int halfSecond = (int) (rate / 512.0) + 1;
    float peak = 0.0f;
    for (int i = 0; i < 3 * halfSecond; ++i)
    {
        if (i == halfSecond) setting.lpfNorm = G10MiniEqCore::lpfNormFromHz (9000.f);
        if (i == 2 * halfSecond) setting.lpfNorm = G10MiniEqCore::kLpfOffNorm;
        for (auto& sample : data) sample = .25f;
        mini.processBlock (&mono, 256, setting);
        if (i < halfSecond) continue;
        for (float sample : data)
        {
            if (! std::isfinite (sample)) return false;
            peak = juce::jmax (peak, std::abs (sample));
            ++checks;
        }
    }
    std::printf ("Mini LPF transition at %.0f Hz, peak %.8g\n", rate, peak);
    return peak < .001f;
}
#endif
}

int main()
{
    for (double rate : { 44100., 48000., 96000., 192000. })
        if (! checkSettledCascade (rate) || ! checkNarrowView (rate)
           #if defined(APEX_LITE) && APEX_LITE
            || ! checkLowPassRamp (rate) || ! checkReentry (rate)
           #endif
            || ! checkBands (rate) || ! checkChannels (rate, 2) || ! checkChannels (rate, 4)
            || ! checkDualMono (rate, 2) || ! checkDualMono (rate, 4))
        {
            std::fprintf (stderr, "G10 mismatch at %.0f Hz after %u checks\n", rate, checks);
            return 1;
        }
    std::printf ("G10 moving bands and independent channel history passed %u checks\n", checks);
}
