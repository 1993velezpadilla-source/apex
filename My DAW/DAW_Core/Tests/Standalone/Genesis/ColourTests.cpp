#include "GenesisColour.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

using APEX::Genesis::Colour;
constexpr double tau = 6.28318530717958647693;
static void check(bool value, const char* message)
{
    if (!value) { std::fprintf(stderr, "%s\n", message); std::exit(1); }
}

// Bin-centred 10 kHz tone at 48 kHz. The first odd harmonic would alias to 18 kHz.
static double aliasAmplitude(int index)
{
    Colour colour;
    double s = 0, c = 0;
    for (int i = -480; i < 4800; ++i)
    {
        float l = float(std::sin(tau * i * 10.0 / 48.0)), r = -l;
        colour.process(l,r,2.0f,index);
        check(l == -r, "stereo symmetry");
        if (i >= 0)
        {
            s += l * std::sin(tau * i * 18.0 / 48.0);
            c += l * std::cos(tau * i * 18.0 / 48.0);
        }
    }
    return std::hypot(s, c) / 2400.0;
}

int main()
{
    std::mt19937 rng(123);
    Colour colour;
    float ls[4096] {}, rs[4096] {};
    constexpr int lag = Colour::latency();
    for (int i = 0; i < 4096; ++i)
    {
        ls[i] = float(int(rng() % 100000) - 50000) / 40000.0f;
        rs[i] = float(int(rng() % 100000) - 50000) / 40000.0f;
        float l = ls[i], r = rs[i];
        colour.process(l, r, 0.f, (i / 201) % 4);
        if (i < lag) check(l == 0 && r == 0, "initial quiet");
        else check(!std::memcmp(&l, &ls[i-lag], sizeof l) && !std::memcmp(&r, &rs[i-lag], sizeof r), "Amount 0 null");
    }
    const double base = aliasAmplitude(0);
    check(base > .01, "alias test has no sensitivity");
    for (int mode = 0; mode < 4; ++mode)
    {
        colour.reset();
        float impulse[2*lag+1] {};
        for (int i = 0; i <= lag*2; ++i)
        {
            float l = i == 0 ? 1.0f : 0.0f, r = 0;
            colour.process(l, r, 2.0f, mode);
            check(r == 0.f, "crosstalk");
            impulse[i] = l;
        }
        check(impulse[lag] > .75f && impulse[lag] < .95f, "constant latency");
        for (int i = 0; i < lag; ++i)
            check(std::abs(impulse[i] - impulse[2*lag-i]) < 2.e-6f, "phase alignment");
        const double level = aliasAmplitude(mode);
        std::printf("%dx   18 kHz alias %.2f dBFS\n", 1 << mode, 20.*std::log10(level));
        if (mode) check(level < .01*base, "poor rejection of third-harmonic fold");
    }
    colour.reset();
    const float steady = 0.8f + (0.8f/std::sqrt(1.0f + 1.32f*1.32f)-0.8f)*0.4f;
    for (int i = 0; i < 16000; ++i)
    {
        float l = 0.8f, r = 0.8f;
        colour.process(l, r, 2.f, (i/707)%4);
        if (i > lag) check(std::abs(l-steady)<1.e-6f && l==r, "mode switch glitch at DC");
    }
    std::puts("Genesis colour PASS");
}
