#include "ApexOptoLevelerCore.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using APEX::Compressor::ApexOptoLevelerCore;
using APEX::Compressor::OptoParameters;

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kRate = 48000.0;

struct Result
{
    double h[11] {};
};

Result run (double pr, bool limit, double inputDb, double freq, bool color)
{
    ApexOptoLevelerCore core;
    core.prepare (kRate);
    OptoParameters p;
    p.peakReduction = pr * 100.0;
    p.gainDb = 14.5;
    p.mix = 1.0;
    p.emphasis = 1.0;
    p.colorDrive = 1.0;
    p.colorEnabled = color;
    p.limit = limit;
    p.voicing = 1;
    core.setParameters (p);

    const int total = (int) std::lround (kRate * 2.0);
    const int settle = (int) std::lround (kRate * 1.0);
    const double amp = std::pow (10.0, inputDb / 20.0);
    std::vector<float> out ((size_t) total);
    for (int pos = 0; pos < total; pos += 512)
    {
        const int n = std::min (512, total - pos);
        float l[512], r[512];
        for (int i = 0; i < n; ++i)
        {
            const double v = amp * std::sin (kTwoPi * freq * (pos + i) / kRate);
            l[i] = (float) v;
            r[i] = (float) v;
        }
        core.process (l, r, n);
        for (int i = 0; i < n; ++i) out[(size_t) (pos + i)] = l[i];
    }

    Result result;
    for (int h = 1; h <= 10; ++h)
    {
        double re = 0.0, im = 0.0;
        for (int i = 0; i < total - settle; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (kTwoPi * i / (total - settle - 1));
            const double v = out[(size_t) (settle + i)] * w;
            re += v * std::cos (kTwoPi * h * freq * i / kRate);
            im += v * std::sin (kTwoPi * h * freq * i / kRate);
        }
        result.h[h] = std::sqrt (re * re + im * im);
    }
    return result;
}

void printCase (double pr, bool limit, double inputDb, double freq, bool color, bool& first)
{
    const Result r = run (pr, limit, inputDb, freq, color);
    const double h1 = std::max (1.0e-30, r.h[1]);
    double thd2 = 0.0;
    for (int h = 2; h <= 10; ++h) thd2 += r.h[h] * r.h[h];
    const char* comma = first ? "" : ",\n";
    first = false;
    std::printf ("%s    {\"pr\": %.2f, \"limit\": %s, \"input_dbfs\": %.0f, \"frequency_hz\": %.0f, "
                 "\"color\": %s, \"thd_db\": %.2f, \"h1\": %.9g, \"h2_db\": %.2f, \"h3_db\": %.2f, "
                 "\"h4_db\": %.2f, \"h5_db\": %.2f, \"h6_db\": %.2f, \"h7_db\": %.2f, \"h8_db\": %.2f, "
                 "\"h9_db\": %.2f, \"h10_db\": %.2f}",
                 comma, pr, limit ? "true" : "false", inputDb, freq, color ? "true" : "false",
                 10.0 * std::log10 (std::max (1.0e-30, thd2 / (h1 * h1))), h1,
                 20.0 * std::log10 (std::max (1.0e-30, r.h[2] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[3] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[4] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[5] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[6] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[7] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[8] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[9] / h1)),
                 20.0 * std::log10 (std::max (1.0e-30, r.h[10] / h1)));
}
} // namespace

int main()
{
    std::printf ("{\n  \"sample_rate\": 48000,\n  \"runs\": [\n");
    bool first = true;
    for (double pr : {0.5, 0.75, 1.0})
        for (bool limit : {false, true})
            for (double db : {-20.0, -12.0, -6.0})
                printCase (pr, limit, db, 1000.0, true, first);
    for (double freq : {100.0, 10000.0})
        for (double db : {-20.0, -12.0})
            printCase (0.5, false, db, freq, true, first);
    std::printf ("\n  ]\n}\n");
    return 0;
}
