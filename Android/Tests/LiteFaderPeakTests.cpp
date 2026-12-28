// C++17 with JUCE headers, APEX_LITE=1. The oracle applies both gains
// before measuring either output, including for overlapping channel views.
#include "../../My DAW/DAW_Core/Source/AudioEngineCore/VolumeRampCore.h"
#include <cstdio>
#include <cstring>
#include <limits>
#include <cstdint>
#include <cstdlib>

int main()
{
    std::uint32_t seed = 271;
    auto sample = [&]() {
        seed = 1664525u * seed + 1013904223u;
        return float(seed >> 8) * 0x1p-22f - 2.0f;
    };
    int blocks = 0;
    constexpr int capacity = 2048;
    float actual[2 * capacity + 8], expected[2 * capacity + 8];
    for (int rate : { 8000, 44100, 48000, 96000, 192000 })
    {
        DAW::VolumeRampCore tested, reference;
        for (auto* ramp : { &tested, &reference }) ramp->prepare(rate, capacity);
        for (int pass = 0; pass < 64; ++pass)
        {
            const float volume = pass % 7 == 0 ? 0.f : std::abs(sample());
            const float pan = pass % 9 == 0 ? 0.f : sample() * .5f;
            for (auto* ramp : { &tested, &reference })
            {
                ramp->setTargetVolume(volume);
                ramp->setTargetPan(pan);
                if (pass % 5 == 0) ramp->reset();
            }
            for (int n : { 0, 1, 2, 3, 4, 5, 7, 16, 31, 32, 64, 127, 128, 257,
                           448, 480, 511, 512, 513, 882, 960, 1024, 2048 })
            {
                for (int gap : { 0, 1, n / 2, n, n + 3 })
                {
                    const int count = n + gap + 4;
                    for (int i = 0; i < count; ++i) actual[i] = sample();
                    if (pass % 3 == 0 && n > 4)
                    {
                        actual[2] = std::numeric_limits<float>::quiet_NaN();
                        actual[3] = -0.f;
                        actual[4] = std::numeric_limits<float>::denorm_min();
                        if (pass % 2) actual[n] = std::numeric_limits<float>::infinity();
                    }
                    std::memcpy(expected, actual, count * sizeof(float));
                    const int l = 1 + (pass % 2 ? gap : 0);
                    const int r = 1 + (pass % 2 ? 0 : gap);
                    reference.applyToStereoBuffer(expected + l, expected + r, n);
                    const auto peaks = tested.applyAndMeasure(actual + l, actual + r, n);
                    auto peak = [&](int ch) {
                        float value = 0.f;
                        for (int i = 0; i < n; ++i)
                            value = std::max(value, std::abs(expected[ch + i]));
                        return value;
                    };
                    if (std::memcmp(expected, actual, count * sizeof(float)) != 0
                        || peaks.left != peak(l) || peaks.right != peak(r)
                        || DAW::lite::samplePeak<false>(actual + l, n) != peak(l)
                        || DAW::lite::samplePeak<false>(actual + r, n) != peak(r))
                    {
                        std::fprintf(stderr, "Mismatch at %d Hz, pass %d, n %d, gap %d\n", rate, pass, n, gap);
                        return 1;
                    }
                    ++blocks;
                }
            }
        }
    }
    std::printf("PASS %d exact gain and peak blocks, including aliases and short tails\n", blocks);
}
