// APEX Opto core measurement harness.
// Builds against the header-only core; no JUCE, no plugin bundle, no allocations
// inside the measured audio path. Outputs JSON for continuity and regression.
#include "ApexOptoLevelerCore.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using APEX::Compressor::ApexOptoLevelerCore;
using APEX::Compressor::OptoParameters;

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kSampleRate = 48000.0;
constexpr double kTwoPi = 2.0 * kPi;

double dbToAmp (double db) { return std::pow (10.0, db / 20.0); }
double ampToDb (double amp) { return 20.0 * std::log10 (std::max (1.0e-30, amp)); }

double rms (const std::vector<float>& x, int start, int count)
{
    double sum = 0.0;
    for (int i = start; i < start + count; ++i)
        sum += static_cast<double> (x[(size_t) i]) * x[(size_t) i];
    return std::sqrt (sum / std::max (1, count));
}

OptoParameters makeParams (double pr, double gainDb, double emphasis, bool limit)
{
    OptoParameters p;
    p.peakReduction = pr * 100.0;
    p.gainDb = gainDb;
    p.mix = 1.0;
    p.emphasis = emphasis;
    p.colorDrive = 1.0;
    p.limit = limit;
    p.colorEnabled = false;
    p.bypass = false;
    p.voicing = 1;
    return p;
}

void staticPoint (double pr, double inputDb, bool limit, double& appliedGainDb, double& thdDb)
{
    ApexOptoLevelerCore core;
    core.prepare (kSampleRate);
    core.setParameters (makeParams (pr, 14.5, 1.0, limit));

    const int total = (int) std::lround (kSampleRate * 2.0);
    const int settle = (int) std::lround (kSampleRate * 1.0);
    const double amp = dbToAmp (inputDb);
    std::vector<float> dry ((size_t) total), wet ((size_t) total);
    for (int i = 0; i < total; ++i)
        dry[(size_t) i] = (float) (amp * std::sin (kTwoPi * 1000.0 * i / kSampleRate));

    for (int i = 0; i < total; i += 512)
    {
        const int n = std::min (512, total - i);
        float l[512], r[512];
        for (int k = 0; k < n; ++k) { l[k] = dry[(size_t) (i + k)]; r[k] = l[k]; }
        core.process (l, r, n);
        for (int k = 0; k < n; ++k) wet[(size_t) (i + k)] = l[k];
    }

    const double dryRms = rms (dry, settle, total - settle);
    const double wetRms = rms (wet, settle, total - settle);
    appliedGainDb = ampToDb (wetRms / dryRms);

    const int start = settle;
    const int count = total - settle;
    double mag1 = 0.0, mag3 = 0.0;
    for (int i = 0; i < count; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (kTwoPi * i / std::max (1, count - 1));
        const double v = wet[(size_t) (start + i)] * w;
        mag1 += v * std::sin (kTwoPi * 1000.0 * i / kSampleRate);
        mag3 += v * std::sin (kTwoPi * 3000.0 * i / kSampleRate);
    }
    thdDb = ampToDb (std::abs (mag3) / std::max (1.0e-30, std::abs (mag1)));
}

struct EnvelopeResult
{
    double steadyReduction = 0.0;
    double a63 = -1.0, a90 = -1.0;
    double t50 = -1.0, t63 = -1.0, t90 = -1.0;
};

EnvelopeResult envelope (double pr, bool limit, double high = 0.25)
{
    ApexOptoLevelerCore core;
    core.prepare (kSampleRate);
    core.setParameters (makeParams (pr, 14.5, 1.0, limit));

    const int total = (int) std::lround (kSampleRate * 6.5);
    const int gateOn = (int) std::lround (kSampleRate * 0.5);
    const int gateOff = (int) std::lround (kSampleRate * 1.5);
    const double low = high * 0.01;
    std::vector<double> red ((size_t) total, 0.0);

    for (int i = 0; i < total; ++i)
    {
        const double amp = (i >= gateOn && i < gateOff) ? high : low;
        float l = (float) (amp * std::sin (kTwoPi * 1000.0 * i / kSampleRate));
        float r = l;
        core.process (&l, &r, 1);
        red[(size_t) i] = core.getGainReductionDb();
    }

    EnvelopeResult out;
    for (int i = gateOff - (int) (0.01 * kSampleRate); i < gateOff; ++i)
        out.steadyReduction = std::max (out.steadyReduction, red[(size_t) i]);
    const double target = out.steadyReduction;
    if (target <= 1.0e-9) return out;

    bool have63 = false, have90 = false;
    for (int i = gateOn; i < gateOff; ++i)
    {
        const double v = red[(size_t) i];
        if (! have63 && v >= 0.63 * target) { out.a63 = (i - gateOn) / kSampleRate * 1000.0; have63 = true; }
        if (! have90 && v >= 0.90 * target) { out.a90 = (i - gateOn) / kSampleRate * 1000.0; have90 = true; }
        if (have63 && have90) break;
    }

    const int guard = (int) std::lround (kSampleRate * 0.05);
    for (int i = gateOff; i < total; ++i)
    {
        if (i < gateOff + guard) continue;
        const double tms = (i - gateOff) / kSampleRate * 1000.0;
        const double v = red[(size_t) i];
        if (out.t50 < 0.0 && v <= 0.50 * target) out.t50 = tms;
        if (out.t63 < 0.0 && v <= 0.37 * target) out.t63 = tms;
        if (out.t90 < 0.0 && v <= 0.10 * target) out.t90 = tms;
        if (out.t50 >= 0.0 && out.t63 >= 0.0 && out.t90 >= 0.0) break;
    }
    return out;
}

double impulseLatency (double sampleRate, bool zeroLatency = false)
{
    ApexOptoLevelerCore core;
    core.prepare (sampleRate);
    if (zeroLatency) core.setZeroLatencyMode (true);
    core.setParameters (makeParams (0.0, 0.0, 0.0, false));
    const int n = (int) std::lround (sampleRate * 0.01);
    std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
    l[10] = 1.0f;
    r[10] = 1.0f;
    core.process (l.data(), r.data(), n);
    int best = -1;
    double bestAbs = 0.0;
    for (int i = 0; i < n; ++i)
        if (std::abs ((double) l[(size_t) i]) > bestAbs)
        { bestAbs = std::abs ((double) l[(size_t) i]); best = i; }
    return best - 10.0;
}

double cpuNanosecondsPerSample()
{
    ApexOptoLevelerCore core;
    core.prepare (kSampleRate);
    core.setParameters (makeParams (0.5, 14.5, 1.0, false));
    const int total = (int) std::lround (kSampleRate * 10.0);
    std::vector<float> l (512), r (512);
    for (int i = 0; i < 512; ++i)
    {
        l[(size_t) i] = (float) (0.1 * std::sin (kTwoPi * 1000.0 * i / kSampleRate));
        r[(size_t) i] = l[(size_t) i];
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < total; i += 512)
        core.process (l.data(), r.data(), 512);
    const auto end = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double> (end - start).count();
    return seconds * 1.0e9 / (double) total;
}

bool stabilityCheck()
{
    ApexOptoLevelerCore core;
    core.prepare (kSampleRate);
    core.setParameters (makeParams (1.0, 29.0, 1.0, true));
    bool finite = true;
    for (int block = 0; block < 64; ++block)
    {
        float l[256], r[256];
        for (int i = 0; i < 256; ++i)
        {
            if (block == 0) { l[i] = std::numeric_limits<float>::quiet_NaN(); r[i] = l[i]; }
            else if (block == 1) { l[i] = std::numeric_limits<float>::infinity(); r[i] = l[i]; }
            else { l[i] = (i & 1) ? 4.0f : -4.0f; r[i] = l[i]; }
        }
        core.process (l, r, 256);
        for (int i = 0; i < 256; ++i)
            if (! std::isfinite (l[i]) || ! std::isfinite (r[i])) finite = false;
    }
    return finite;
}
} // namespace

int main()
{
    std::printf ("{\n");
    std::printf ("  \"sample_rate\": %.0f,\n", kSampleRate);
    std::printf ("  \"latency_samples_44100\": %.0f,\n", impulseLatency (44100.0));
    std::printf ("  \"latency_samples_48000\": %.0f,\n", impulseLatency (48000.0));
    std::printf ("  \"latency_samples_96000\": %.0f,\n", impulseLatency (96000.0));
    std::printf ("  \"zero_latency_samples_44100\": %.0f,\n", impulseLatency (44100.0, true));
    std::printf ("  \"zero_latency_samples_48000\": %.0f,\n", impulseLatency (48000.0, true));
    std::printf ("  \"zero_latency_samples_96000\": %.0f,\n", impulseLatency (96000.0, true));
    std::printf ("  \"cpu_ns_per_sample\": %.2f,\n", cpuNanosecondsPerSample());
    std::printf ("  \"stability_finite\": %s,\n", stabilityCheck() ? "true" : "false");

    std::printf ("  \"static\": [\n");
    bool first = true;
    for (double pr : {0.0, 0.25, 0.5, 0.75, 1.0})
    {
        for (bool limit : {false, true})
        {
            for (double level : {-40.0, -20.0, -12.0, -6.0})
            {
                double gain = 0.0, thd = 0.0;
                staticPoint (pr, level, limit, gain, thd);
                std::printf ("%s    {\"pr\": %.2f, \"limit\": %s, \"input_dbfs\": %.1f, \"applied_gain_db\": %.3f, \"thd_db\": %.2f}\n",
                             first ? "" : ",\n", pr, limit ? "true" : "false", level, gain, thd);
                first = false;
            }
        }
    }
    std::printf ("  ],\n  \"envelope\": [\n");
    first = true;
    for (double pr : {0.5, 0.75, 1.0})
    {
        for (bool limit : {false, true})
        {
            const auto e = envelope (pr, limit);
            std::printf ("%s    {\"pr\": %.2f, \"limit\": %s, \"steady_reduction_db\": %.3f, \"a63_ms\": %.2f, \"a90_ms\": %.2f, \"t50_ms\": %.2f, \"t63_ms\": %.2f, \"t90_ms\": %.2f}\n",
                         first ? "" : ",\n", pr, limit ? "true" : "false", e.steadyReduction,
                         e.a63, e.a90, e.t50, e.t63, e.t90);
            first = false;
        }
    }
    std::printf ("  ],\n  \"level_envelope\": [\n");
    first = true;
    for (double pr : {0.5, 1.0})
        for (bool limit : {false, true})
            for (double db : {-20.0, -6.0})
            {
                const auto e = envelope (pr, limit, dbToAmp (db));
                std::printf ("%s    {\"pr\": %.2f, \"limit\": %s, \"input_dbfs\": %.0f, \"steady_reduction_db\": %.3f, \"a90_ms\": %.2f, \"t50_ms\": %.2f, \"t63_ms\": %.2f, \"t90_ms\": %.2f}\n",
                             first ? "" : ",\n", pr, limit ? "true" : "false", db, e.steadyReduction,
                             e.a90, e.t50, e.t63, e.t90);
                first = false;
            }
    std::printf ("  ]\n}\n");
    return 0;
}


