#include "ApexOptoLevelerCore.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

using APEX::Compressor::ApexOptoLevelerCore;
using APEX::Compressor::OptoParameters;

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

double percentile (std::vector<double> v, double p)
{
    if (v.empty()) return 0.0;
    std::sort (v.begin(), v.end());
    const std::size_t i = std::min (v.size() - 1, (std::size_t) std::floor (p * (double) (v.size() - 1)));
    return v[i];
}

OptoParameters params()
{
    OptoParameters p;
    p.peakReduction = 50.0;
    p.gainDb = 14.5;
    p.mix = 1.0;
    p.emphasis = 1.0;
    p.colorEnabled = false;
    p.voicing = 1;
    return p;
}

void runCase (double rate, int block, bool zeroLatency, bool& first)
{
    ApexOptoLevelerCore core;
    core.prepare (rate);
    if (zeroLatency) core.setZeroLatencyMode (true);
    core.setParameters (params());

    const int seconds = 2;
    const int total = (int) std::lround (rate * seconds);
    std::vector<float> l ((size_t) block), r ((size_t) block);
    std::vector<double> times;
    times.reserve ((size_t) (total / block));
    int overruns = 0;
    const double budgetNs = (double) block / rate * 1.0e9;

    for (int pos = 0; pos < total; pos += block)
    {
        const int n = std::min (block, total - pos);
        for (int i = 0; i < n; ++i)
        {
            const double v = 0.1 * std::sin (kTwoPi * 1000.0 * (pos + i) / rate);
            l[(size_t) i] = (float) v;
            r[(size_t) i] = (float) v;
        }
        const auto start = std::chrono::steady_clock::now();
        core.process (l.data(), r.data(), n);
        const auto end = std::chrono::steady_clock::now();
        const double ns = std::chrono::duration<double, std::nano> (end - start).count();
        times.push_back (ns);
        if (ns > budgetNs) ++overruns;
    }

    const double samples = (double) total;
    double sum = 0.0;
    for (double t : times) sum += t;
    const double meanNs = sum / (double) times.size();
    const double nsPerSample = meanNs / (double) block;
    const double realtime = 1.0 / (nsPerSample * 1.0e-9 * rate);
    const char* comma = first ? "" : ",\n";
    first = false;
    std::printf ("%s    {\"rate\": %.0f, \"block\": %d, \"zero_latency\": %s, "
                 "\"ns_per_sample\": %.3f, \"block_mean_ns\": %.1f, \"block_p50_ns\": %.1f, "
                 "\"block_p95_ns\": %.1f, \"block_p99_ns\": %.1f, \"block_max_ns\": %.1f, "
                 "\"realtime_factor\": %.1f, \"overruns\": %d}",
                 comma, rate, block, zeroLatency ? "true" : "false",
                 nsPerSample, meanNs, percentile (times, 0.50),
                 percentile (times, 0.95), percentile (times, 0.99),
                 percentile (times, 1.0), realtime, overruns);
}
} // namespace

int main()
{
    std::printf ("{\n  \"sample_rates\": [44100, 48000, 88200, 96000, 192000],\n");
    std::printf ("  \"block_sizes\": [32, 64, 128, 256, 512, 1024, 2048],\n");
    std::printf ("  \"runs\": [\n");
    bool first = true;
    for (double rate : {44100.0, 48000.0, 88200.0, 96000.0, 192000.0})
        for (int block : {32, 64, 128, 256, 512, 1024, 2048})
            runCase (rate, block, false, first);
    for (double rate : {48000.0, 96000.0})
        for (int block : {32, 64, 128, 256, 512, 1024, 2048})
            runCase (rate, block, true, first);
    std::printf ("\n  ]\n}\n");
    return 0;
}
