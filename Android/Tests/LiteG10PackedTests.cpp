// C++17, with JUCE, APEX_LITE=1 and the same compiler options as the app.
// Check all 1,024 active-band masks. Short chunks force the scalar path.
#include "../../My DAW/DAW_Core/Source/G10Core/G10CurveEngineCore.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace APEX::G10;
int main()
{
    constexpr int capacity = 513;
    float packed[2][capacity], scalar[2][capacity];
    unsigned samples = 0;
    unsigned seed = 499;
    for (int rate : { 44100, 96000, 192000, 384000 })
        for (int mask = 0; mask < (1 << kNumBands); ++mask)
        {
            G10CurveEngineCore a, b;
            for (int band = 0; band < kNumBands; ++band)
            {
                const float db = (mask & (1 << band)) ? (band % 2 ? -2.25f : 7.5f) : 0.0f;
                a.setBandTargetGainDb (band, db);
                b.setBandTargetGainDb (band, db);
            }
            a.prepare (rate, capacity, 2);
            b.prepare (rate, capacity, 2);
            for (int pass = 0; pass < 3; ++pass)
            {
                // Excite the tails, feed silence, then resume during a ramp.
                if (pass == 2)
                {
                    a.setBandTargetGainDb (mask % kNumBands, -8.9f);
                    b.setBandTargetGainDb (mask % kNumBands, -8.9f);
                }
                for (int n : { 3, 127, 128, 129, 256, 513, 17 })
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int s = 0; s < n; ++s)
                        {
                            seed = 1664525u * seed + 1013904223u;
                            packed[ch][s] = scalar[ch][s] = pass == 1 ? 0.0f
                                : ((float) (seed >> 8) - 8388608.0f) * 0x1p-28f;
                        }
                    float* block[] { packed[0], packed[1] };
                    a.processBlock (block, 2, n);
                    for (int pos = 0; pos < n; pos += 47)
                    {
                        float* part[] { scalar[0] + pos, scalar[1] + pos };
                        b.processBlock (part, 2, juce::jmin (47, n - pos));
                    }
                    for (int ch = 0; ch < 2; ++ch)
                        for (int s = 0; s < n; ++s)
                        {
                            if (! std::isfinite (packed[ch][s]) ||
                                std::memcmp (&packed[ch][s], &scalar[ch][s], sizeof (float)) != 0)
                            {
                                std::fprintf (stderr, "rate=%d bands=%d pass=%d n=%d ch=%d sample=%d\n",
                                              rate, mask, pass, n, ch, s);
                                return 1;
                            }
                            ++samples;
                        }
                }
            }
        }
    std::printf ("APEX_LITE_G10_EXACT samples=%u\n", samples);
}
