#include "GenesisLimiter.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

namespace
{
using APEX::Genesis::Limiter;
unsigned long long checks = 0;
void require(bool ok, const char* msg)
{
    ++checks;
    if (!ok) { std::fprintf(stderr, "%s\n", msg); std::exit(EXIT_FAILURE); }
}

void verify(int fs)
{
    Limiter limiter;
    limiter.prepare(fs);
    const int delay = limiter.latency();
    require(delay == std::lround(0.002 * fs), "Unexpected latency");

    // Exact delayed copy even for over-range material and non-unity drive.
    std::mt19937 rng(1993);
    std::uniform_real_distribution<float> sample(-8.0f, 8.0f);
    std::vector<float> left(delay, 0.0f), right(delay, 0.0f);
    for (int n = 0; n < fs; ++n)
    {
        float l = sample(rng), r = n == 1 ? -0.0f : sample(rng);
        left.push_back(l); right.push_back(r);
        limiter.process(l, r, 5.0f, 0.0f);
        require(!std::memcmp(&l, &left[n], sizeof(float))
             && !std::memcmp(&r, &right[n], sizeof(float)), "Bypass changed samples");
        require(limiter.reductionDb() == 0.0f, "Bypass meter");
    }

    limiter.reset();
    constexpr float maxSample = 0.8912509083747864f;
    for (int n = 0; n < fs; ++n)
    {
        // Include a strictly decreasing run to fill the detector queue.
        float l = n < fs / 4 ? 5.0f - 4.0f * n / fs : sample(rng);
        float r = -0.5f * l;
        const float drive = 1.0f + std::abs(sample(rng));
        limiter.process(l, r, drive, 1.0f);
        require(std::abs(l) <= maxSample && std::abs(r) <= maxSample, "Peak exceeded ceiling");
        require(r == -0.5f * l, "Stereo image drift");
    }

    limiter.reset();
    for (int n = 0; n <= delay; ++n)
    {
        float l = n == 0 ? 0.125f : 0.0f, r = -2.0f * l;
        limiter.process(l, r, n == 0 ? 2.0f : 1.0f, 1.0f);
        require(l == (n == delay ? 0.25f : 0.0f) && r == -2.0f * l, "Drive timing");
    }

    // A single peak should reduce gain smoothly in advance and recover
    // faster than a long passage of equally high peaks.
    auto after = [&](int duration)
    {
        limiter.reset();
        float previous = 0.0f;
        for (int n = 0; n < delay * 3 + duration + fs / 20; ++n)
        {
            float l = 0.125f;
            float r = n >= 2 * delay && n < 2 * delay + duration ? -4.0f : 0.0f;
            limiter.process(l, r, 1.0f, 1.0f);
            if (n > delay)
                require(std::abs(l - previous) < 0.005f, "Gain discontinuity");
            if (n == 3 * delay)
                require(std::abs(r + maxSample) < 1.0e-6f, "Impulse gain");
            previous = l;
        }
        return limiter.reductionDb();
    };
    const float isolated = after(1), sustained = after(fs / 2);
    require(isolated > 0.0f && isolated + 1.0f < sustained, "Adaptive release");

    limiter.reset();
    for (int n = 0; n < fs; ++n)
    {
        float l = sample(rng), r = sample(rng);
        if (n % 101 == 0) l = std::numeric_limits<float>::quiet_NaN();
        if (n % 17 == 0) r = std::numeric_limits<float>::infinity();
        limiter.process(l, r, 2.0f, 1.0f);
        require(std::isfinite(l) && std::isfinite(r)
             && std::max(std::abs(l), std::abs(r)) <= maxSample, "Invalid sample");
    }

    limiter.reset();
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < delay + 5; ++i)
    {
        l = r = 0.0f;
        limiter.process(l, r, 1.0f, 1.0f);
        require(l == 0.0f && r == 0.0f && limiter.reductionDb() == 0.0f, "Reset contamination");
    }
    std::printf("%d Hz, %d samples, GR at +50 ms %.2f dB / %.2f dB\n",
                fs, delay, isolated, sustained);
}
}

int main()
{
    for (int fs : {32000, 44100, 48000, 88200, 96000, 176400, 192000}) verify(fs);
    std::printf("%llu checks passed\n", checks);
}
