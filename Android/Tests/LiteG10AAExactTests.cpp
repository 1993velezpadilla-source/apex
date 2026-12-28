// Compare the Lite block path with the original scalar sequence, including
// the first and last sample, retained state and both resampling phases.
#include "../../My DAW/DAW_Core/Source/G10Core/G10AnalogEngineCore.h"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cmath>

namespace
{
using APEX::G10::G10ButterworthAA;
using APEX::G10::G10OversamplerCore;

#if defined(APEX_LITE) && APEX_LITE
template<int Factor>
bool checkRate (double rate, unsigned& checked)
{
    G10ButterworthAA up, down, referenceUp, referenceDown;
    constexpr int maxBlock = 2048;
    float in[maxBlock], high[Factor * maxBlock], out[maxBlock];
    constexpr auto ratio = Factor == 2 ? G10OversamplerCore::kAaCutoffRatio2x
                                       : G10OversamplerCore::kAaCutoffRatio4x;
    for (auto* filter : { &up, &down, &referenceUp, &referenceDown })
        filter->setCoefficients (float (rate * .5) * ratio, rate * Factor, Factor == 2 ? 8 : 10);

    std::uint32_t seed = 681;
    for (int pass = 0; pass < 6; ++pass)
    {
        if (pass == 4)
            for (auto* filter : { &up, &down, &referenceUp, &referenceDown })
                filter->reset();
        for (int n : { 1, 17, 31, 32, 33, 64, 127, 256, 448, 512, 2048, 3 })
        {
            for (int i = 0; i < n; ++i)
            {
                seed = 1664525u * seed + 1013904223u;
                in[i] = pass == 1 || pass == 5 ? 0.f : pass == 4 ? float (i == 0)
                      : (float (seed >> 8) - 8388608.f) * (pass == 3 ? 0x1p-119f : 0x1p-24f);
            }
            up.interpolate<Factor> (in, high, n);
            down.decimate<Factor> (high, out, n);
            for (int i = 0; i < n; ++i)
            {
                float y = 0.f;
                for (int k = 0; k < Factor; ++k)
                {
                    const float x = referenceUp.process (k == 0 ? in[i] : 0.f) * Factor;
                    if (! std::isfinite (x) || std::memcmp (&x, &high[i * Factor + k], sizeof x))
                        return false;
                    ++checked;
                    y = referenceDown.process (x);
                }
                if (! std::isfinite (y) || std::memcmp (&y, &out[i], sizeof y))
                    return false;
                ++checked;
            }
        }
    }
    return true;
}
#endif
}

int main()
{
#if defined(APEX_LITE) && APEX_LITE
    unsigned checked = 0;
    for (int rate : { 8000, 44100, 48000, 96000, 192000, 384000 })
        if (! checkRate<2> (rate, checked) || ! checkRate<4> (rate, checked))
        {
            std::fprintf (stderr, "AA mismatch at %d Hz after %u samples\n", rate, checked);
            return 1;
        }
    std::printf ("APEX_LITE_G10_AA_EXACT samples=%u\n", checked);
#else
    std::puts ("Lite oversampling test requires APEX_LITE=1");
#endif
}
