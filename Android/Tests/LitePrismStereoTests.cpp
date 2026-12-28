// Clang C++17, -O3 -DAPEX_LITE=1. Compare each lane against an independent
// mono chain, including state after invalid input or output overflow.
#include "../../My DAW/DAW_Core/Source/ParametricEQCore/ParametricEQEngine.h"
#include <cstdio>
#include <cstring>
#include <limits>

int main()
{
    using namespace APEX::ParametricEQ;
    constexpr int capacity = 513;
    unsigned checked = 0;
    std::uint32_t seed = 91204;
    for (int rate : { 8000, 44100, 48000, 96000, 192000, 384000 })
        for (auto shape : { FilterShape::Bell, FilterShape::LowShelf, FilterShape::HighShelf,
                            FilterShape::Notch, FilterShape::BandPass, FilterShape::AllPass })
        {
            Engine stereo, mono[2];
            stereo.prepare (rate, capacity, 2);
            for (auto& engine : mono) engine.prepare (rate, capacity, 1);
            for (int i = 0; i < 8; ++i)
            {
                BandSettings band;
                band.enabled = true;
                band.shape = shape;
                band.frequencyHz = 40.0 * (1 << i);
                band.q = i + 0.51;
                band.gainDb = i % 2 ? -5.5 : 9.0;
                if (! stereo.setBand (i, band)) return 2;
                for (auto& engine : mono)
                    if (! engine.setBand (i, band)) return 2;
            }
            for (int pass = 0; pass < 6; ++pass)
                for (int n : { 1, 17, 64, 128, 256, 448, 512, 513 })
                {
                    float data[2][capacity], reference[2][capacity];
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < n; ++i)
                        {
                            seed = seed * 1664525u + 1013904223u;
                            float x = float (seed >> 8) * 0x1p-23f - 1.0f;
                            if (pass == 1) x = 0.0f;
                            if (pass == 2) x *= 1.0e-31f;
                            if (pass == 3 && (i + ch) % 17 == 0)
                                x = ch ? std::numeric_limits<float>::infinity()
                                       : std::numeric_limits<float>::quiet_NaN();
                            if (pass == 4 && ch == 0) x *= std::numeric_limits<float>::max();
                            data[ch][i] = reference[ch][i] = x;
                        }
                    float* block[] { data[0], data[1] };
                    stereo.process (block, 2, n);
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        float* lane = reference[ch];
                        mono[ch].process (&lane, 1, n);
                        for (int i = 0; i < n; ++i)
                        {
                            if (! std::isfinite (data[ch][i])
                                || std::memcmp (&data[ch][i], lane + i, sizeof (float)))
                            {
                                std::fprintf (stderr, "rate=%d shape=%d pass=%d n=%d ch=%d sample=%d\n",
                                              rate, int (shape), pass, n, ch, i);
                                return 1;
                            }
                            ++checked;
                        }
                    }
                }
        }
    std::printf ("APEX_LITE_PRISM_STEREO samples=%u\n", checked);
}
