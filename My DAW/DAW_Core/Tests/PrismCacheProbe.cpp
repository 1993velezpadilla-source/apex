// c++ -O3 -std=c++17 PrismCacheProbe.cpp -o prism-cache && ./prism-cache
#include "../Source/ParametricEQUI/PrismResponseCache.h"
#include "../Source/ParametricEQCore/PrismLogUnits.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace APEX::ParametricEQ;

namespace
{
struct Parameter
{
    std::atomic<float> normalised { 0.0f };
    mutable int conversions = 0;
    float getValue() const noexcept { return normalised.load (std::memory_order_relaxed); }
    float fromNormalised (float x) const noexcept
    {
        ++conversions;
        return 0.025f * std::pow (4000.f, x);
    }
};

void require (bool ok, int line)
{
    if (! ok)
    {
        std::fprintf (stderr, "Prism cache mismatch at line %d\n", line);
        std::abort();
    }
}
#define CHECK(x) require ((x), __LINE__)

void testUnits()
{
    std::array<Parameter, 4 * kMaxBands> controls;
    std::array<PrismLogUnits, 4 * kMaxBands> entries;
    int conversions = 0;
    for (int i = 0; i < 2048; ++i)
    {
        const auto slot = (i * 43) % controls.size();
        controls[slot].normalised.store (float ((i * 17) % 1025) / 1024.f);
        for (std::size_t b = 0; b < controls.size(); ++b)
        {
            const float expected = 0.025f * std::pow (4000.f, controls[b].getValue());
            const float actual = entries[b].read (controls[b]);
            CHECK (std::memcmp (&expected, &actual, sizeof (float)) == 0);
        }
    }
    for (const auto& p : controls) conversions += p.conversions;
    CHECK (conversions <= 4 * kMaxBands + 2048);
    std::printf ("%d conversions for %d normalised control reads.\n", conversions, 2048 * 4 * kMaxBands);
}

using Cache = PrismResponseCache;
int gridFor (const Cache::Bands& bands, Cache::Grid& grid, int width)
{
    const int count = std::clamp (width / 3, 200, 510);
    int n = count;
    for (int i = 0; i < count; ++i)
        grid[i] = 20.0 * std::exp (double (i) / (count - 1) * std::log (1500.0));
    for (const auto& band : bands)
        if (band.enabled && ! band.bypassed)
            for (double k : { -1., -.5, 0., .5, 1. })
                grid[n++] = std::clamp (band.frequencyHz * std::exp (k / std::max (.1, band.q)), 20., 30000.);
    std::sort (grid.begin(), grid.begin() + n);
    return n;
}

Cache::Bands makeBands (int count)
{
    Cache::Bands bands {};
    for (int b = 0; b < count; ++b)
    {
        auto& s = bands[b];
        s.enabled = true;
        s.frequencyHz = std::min (39000., 10. * std::exp (.38 * b));
        s.q = b % 2 ? 99.0 : .03;
        s.slopeDbPerOctave = 53.7;
        s.shape = static_cast<FilterShape> (b % 10);
        s.gainDb = b % 2 ? 14.5 : -21.;
    }
    return bands;
}

double referenceDb (const ResponseCore::PreparedBandResponse& f, double hz, double rate)
{
    return 20. * std::log10 (std::max (1.e-8, std::abs (f.response (hz, rate))));
}

void testResponse()
{
    Cache cache;
    auto bands = makeBands (kMaxBands);
    Cache::Grid hz;
    int checked = 0;
    for (int frame = 0; frame < 120; ++frame)
    {
        const double rate = frame < 40 ? 44100. : frame < 85 ? 48000. : 96000.;
        const auto mode = frame % 27 < 12 ? DesignMode::Realtime : DesignMode::AnalogMatched;
        auto& s = bands[(frame * 7) % kMaxBands];
        switch (frame % 11)
        {
            case 0: s.gainDb = frame % 36; break;
            case 1: s.enabled = ! s.enabled; break;
            case 2: s.bypassed = ! s.bypassed; break;
            case 3: s.frequencyHz = 32. + 30. * frame; break;
            case 4: s.q = frame * .05 + .1; break;
            case 5: s.placement = ChannelPlacement::Side; break;
            case 6: s.slopeDbPerOctave = 95.5; break;
            case 7: s.shape = FilterShape::HighCut; break;
        }
        const int n = gridFor (bands, hz, frame % 35 < 18 ? 1800 : 480);
        cache.update (bands, mode, rate, hz, n);
        for (int b = 0; b < kMaxBands; ++b)
        {
            if (! bands[b].enabled || bands[b].bypassed) continue;
            const auto filter = ResponseCore::prepareBandResponse (bands[b], mode, rate);
            for (int i = 0; i < n; ++i)
            {
                const double expected = referenceDb (filter, hz[i], rate);
                const double actual = cache.db (b, i);
                CHECK (std::memcmp (&actual, &expected, sizeof (double)) == 0);
                ++checked;
            }
        }
    }
    std::printf ("%d exact dB values across 120 edits.\n", checked);
}

// Isolate the response calculation. Paths, pixels and FFT are excluded.
double drag (int count, bool cached, double& checksum)
{
    auto bands = makeBands (count);
    Cache cache;
    Cache::Grid hz;
    std::array<ResponseCore::PreparedBandResponse, kMaxBands> filters;
    checksum = 0;
    constexpr double rate = 48000.;
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 100; ++frame)
    {
        bands[0].frequencyHz = 200. + frame * 4.;
        bands[0].q = 14.;
        const int n = gridFor (bands, hz, 1080);
        if (cached)
            cache.update (bands, DesignMode::Realtime, rate, hz, n);
        else
            for (int b = 0; b < count; ++b)
                filters[b] = ResponseCore::prepareBandResponse (bands[b], DesignMode::Realtime, rate);
        for (int i = 0; i < n; ++i)
            for (int b = 0; b < count; ++b)
                checksum += cached ? cache.db (b, i) : referenceDb (filters[b], hz[i], rate);
    }
    return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
}
}

int main()
{
    testUnits();
    testResponse();
    for (int count : { 1, 8, 24 })
    {
        double a = 0, b = 0;
        const double before = drag (count, false, a);
        const double after = drag (count, true, b);
        CHECK (a == b);
        std::printf ("%d bands, 100 drag evaluations: raw %.2f ms, cached %.2f ms.\n", count, before, after);
    }
}
