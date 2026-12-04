#include "ApexOptoLevelerCore.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using APEX::Compressor::ApexOptoLevelerCore;
using APEX::Compressor::OptoParameters;

namespace
{
struct Wav
{
    int channels = 0;
    int sampleRate = 0;
    int bits = 0;
    int format = 0;
    std::vector<float> left;
    std::vector<float> right;
};

bool readWav (const char* path, Wav& w)
{
    FILE* f = std::fopen (path, "rb");
    if (! f) return false;
    std::fseek (f, 0, SEEK_END);
    const long size = std::ftell (f);
    std::fseek (f, 0, SEEK_SET);
    if (size <= 0) { std::fclose (f); return false; }
    std::vector<unsigned char> data ((size_t) size);
    const size_t got = std::fread (data.data(), 1, data.size(), f);
    std::fclose (f);
    if (got != data.size() || data.size() < 44) return false;

    auto u16 = [&] (size_t p) { return (int) data[p] | ((int) data[p + 1] << 8); };
    auto u32 = [&] (size_t p) { return (unsigned) data[p] | ((unsigned) data[p + 1] << 8)
                                   | ((unsigned) data[p + 2] << 16) | ((unsigned) data[p + 3] << 24); };

    size_t pos = 12;
    size_t dataOffset = 0, dataSize = 0;
    while (pos + 8 <= data.size())
    {
        const std::string id ((const char*) &data[pos], 4);
        const size_t chunk = u32 (pos + 4);
        if (id == "fmt " && pos + 16 <= data.size())
        {
            w.format = u16 (pos + 8);
            w.channels = u16 (pos + 10);
            w.sampleRate = (int) u32 (pos + 12);
            w.bits = u16 (pos + 22);
        }
        else if (id == "data")
        {
            dataOffset = pos + 8;
            dataSize = std::min (chunk, data.size() - dataOffset);
        }
        pos += 8 + chunk + (chunk & 1);
    }
    if (w.channels < 1 || w.bits <= 0 || dataOffset == 0) return false;

    const int bytes = w.bits / 8;
    const size_t frames = dataSize / ((size_t) bytes * (size_t) w.channels);
    w.left.resize (frames);
    w.right.resize (frames);
    for (size_t i = 0; i < frames; ++i)
    {
        float s[2] = {0.0f, 0.0f};
        for (int c = 0; c < w.channels && c < 2; ++c)
        {
            const size_t p = dataOffset + (i * (size_t) w.channels + (size_t) c) * (size_t) bytes;
            if (w.format == 3 && w.bits == 32)
            {
                float v;
                std::memcpy (&v, &data[p], 4);
                s[c] = v;
            }
            else if (w.bits == 16)
            {
                const int16_t v = (int16_t) (data[p] | (data[p + 1] << 8));
                s[c] = (float) v / 32768.0f;
            }
            else if (w.bits == 24)
            {
                int32_t v = (int32_t) (data[p] | (data[p + 1] << 8) | (data[p + 2] << 16));
                if (v & 0x800000) v |= ~0xFFFFFF;
                s[c] = (float) v / 8388608.0f;
            }
            else if (w.bits == 32)
            {
                int32_t v = (int32_t) u32 (p);
                s[c] = (float) v / 2147483648.0f;
            }
        }
        w.left[i] = s[0];
        w.right[i] = w.channels > 1 ? s[1] : s[0];
    }
    return true;
}

double rms (const std::vector<float>& v, size_t start)
{
    double sum = 0.0;
    for (size_t i = start; i < v.size(); ++i) sum += (double) v[i] * v[i];
    return std::sqrt (sum / (double) std::max<size_t> (1, v.size() - start));
}

double correlation (const std::vector<float>& a, const std::vector<float>& b, size_t start)
{
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (size_t i = start; i < std::min (a.size(), b.size()); ++i)
    { ab += (double) a[i] * b[i]; aa += (double) a[i] * a[i]; bb += (double) b[i] * b[i]; }
    return ab / std::sqrt (std::max (1.0e-30, aa * bb));
}

bool writeWav24 (const char* path, int channels, int sampleRate,
                 const std::vector<float>& left, const std::vector<float>& right)
{
    const int bytes = 3;
    const unsigned dataSize = (unsigned) (left.size() * (size_t) channels * (size_t) bytes);
    std::vector<unsigned char> h (44, 0);
    auto put16 = [&] (size_t p, unsigned v) { h[p] = (unsigned char) (v & 0xff); h[p + 1] = (unsigned char) ((v >> 8) & 0xff); };
    auto put32 = [&] (size_t p, unsigned v) { h[p] = (unsigned char) (v & 0xff); h[p + 1] = (unsigned char) ((v >> 8) & 0xff); h[p + 2] = (unsigned char) ((v >> 16) & 0xff); h[p + 3] = (unsigned char) ((v >> 24) & 0xff); };
    std::memcpy (h.data(), "RIFF", 4);
    put32 (4, 36 + dataSize);
    std::memcpy (h.data() + 8, "WAVEfmt ", 8);
    put32 (16, 16);
    put16 (20, 1);
    put16 (22, (unsigned) channels);
    put32 (24, (unsigned) sampleRate);
    put32 (28, (unsigned) sampleRate * (unsigned) channels * (unsigned) bytes);
    put16 (32, (unsigned) channels * (unsigned) bytes);
    put16 (34, 24);
    std::memcpy (h.data() + 36, "data", 4);
    put32 (40, dataSize);
    FILE* f = std::fopen (path, "wb");
    if (! f) return false;
    std::fwrite (h.data(), 1, h.size(), f);
    for (size_t i = 0; i < left.size(); ++i)
    {
        for (int c = 0; c < channels; ++c)
        {
            const double v = std::clamp ((double) (c == 0 ? left[i] : right[i]), -1.0, 1.0);
            const int32_t s = (int32_t) std::lround (v * 8388607.0);
            unsigned char b[3] = { (unsigned char) (s & 0xff), (unsigned char) ((s >> 8) & 0xff), (unsigned char) ((s >> 16) & 0xff) };
            std::fwrite (b, 1, 3, f);
        }
    }
    std::fclose (f);
    return true;
} } // namespace

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::printf ("usage: opto-wav-compare <dry.wav> <reference.wet.wav> [pr] [limit] [emphasis] [gain_db] [zero]\n");
        return 2;
    }
    Wav dry, ref;
    if (! readWav (argv[1], dry) || ! readWav (argv[2], ref))
    {
        std::printf ("{\"error\":\"wav read failed\"}\n");
        return 1;
    }
    OptoParameters p;
    p.peakReduction = argc > 3 ? std::atof (argv[3]) * 100.0 : 50.0;
    p.limit = argc > 4 ? std::atoi (argv[4]) != 0 : false;
    p.emphasis = argc > 5 ? std::atof (argv[5]) : 1.0;
    p.gainDb = argc > 6 ? std::atof (argv[6]) : 14.5;
    p.mix = 1.0;
    p.colorEnabled = argc > 9 ? std::atoi (argv[9]) != 0 : false;
    p.voicing = 1;
    const int refShift = argc > 8 ? std::atoi (argv[8]) : 0;
    const char* outWav = argc > 10 ? argv[10] : nullptr;
    const int detectorLookahead = argc > 11 ? std::atoi (argv[11]) : 0;
    const double outputGainDb = argc > 12 ? std::atof (argv[12]) : 0.0;

    ApexOptoLevelerCore core;
    core.prepare (dry.sampleRate);
    if (argc > 7 && std::atoi (argv[7]) != 0) core.setZeroLatencyMode (true);
    if (argc > 11) core.setDetectorLookaheadSamples (detectorLookahead);
    core.setParameters (p);

    std::vector<float> outL = dry.left;
    std::vector<float> outR = dry.right;
    for (size_t pos = 0; pos < dry.left.size(); pos += 512)
    {
        const size_t n = std::min<size_t> (512, dry.left.size() - pos);
        core.process (outL.data() + pos, outR.data() + pos, (int) n);
    }

    if (outputGainDb != 0.0)
    {
        const double g = std::pow (10.0, outputGainDb / 20.0);
        for (float& v : outL) v = (float) (v * g);
        for (float& v : outR) v = (float) (v * g);
    }
    const size_t start = (size_t) std::max (0, core.latencySamples() + 200);
    const double dryRms = rms (dry.left, start);
    const size_t refStart = start + (size_t) std::max (0, refShift);
    const double refRms = rms (ref.left, refStart);
    const double outRms = rms (outL, start);
    double errSum = 0.0, ab = 0.0, aa = 0.0, bb = 0.0;
    const size_t count = std::min (outL.size() - start, ref.left.size() - refStart);
    for (size_t i = 0; i < count; ++i)
    {
        const double a = outL[start + i];
        const double b = ref.left[refStart + i];
        const double e = a - b;
        errSum += e * e;
        ab += a * b;
        aa += a * a;
        bb += b * b;
    }
    const double errRms = std::sqrt (errSum / (double) std::max<size_t> (1, count));
    const double corr = ab / std::sqrt (std::max (1.0e-30, aa * bb));
    if (outWav != nullptr) writeWav24 (outWav, 2, dry.sampleRate, outL, outR);
    std::printf ("{\n  \"sample_rate\": %d,\n"
                 "  \"latency_samples\": %d,\n  \"dry_rms\": %.9g,\n  \"reference_rms\": %.9g,\n"
                 "  \"core_rms\": %.9g,\n  \"core_vs_reference_rms_db\": %.3f,\n"
                 "  \"null_residual_db\": %.3f,\n  \"correlation\": %.6f\n}\n",
                 dry.sampleRate, core.latencySamples(), dryRms, refRms, outRms,
                 20.0 * std::log10 (outRms / std::max (1.0e-30, refRms)),
                 20.0 * std::log10 (errRms / std::max (1.0e-30, refRms)), corr);
    return 0;
}
