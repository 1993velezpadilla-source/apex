#pragma once
#include <cmath>
#include <cstring>

namespace DAW::lite
{
// For disjoint channels the fader can publish the peak of the samples it
// just wrote. A read-only meter uses the identical peak reduction with no
// gain operation. Ordered comparisons ignore NaNs, including in a SIMD lane.
template <bool ApplyGain>
inline float samplePeak(const float* samples, int frames,
                        const float* gains = nullptr, float* output = nullptr) noexcept
{
    float peak = 0.0f;
    int i = 0;
   #if (defined(__aarch64__) || defined(__SSE2__)) && (defined(__GNUC__) || defined(__clang__))
    using Quad = float __attribute__((vector_size(16)));
    Quad maximum{};
    for (; frames - i >= 4; i += 4)
    {
        Quad block;
        std::memcpy(&block, samples + i, sizeof(block));
        if constexpr (ApplyGain)
        {
            Quad gain;
            std::memcpy(&gain, gains + i, sizeof(gain));
            block *= gain;
            std::memcpy(output + i, &block, sizeof(block));
        }
        const Quad magnitude { std::abs(block[0]), std::abs(block[1]),
                               std::abs(block[2]), std::abs(block[3]) };
        maximum = magnitude > maximum ? magnitude : maximum;
    }
    for (int lane = 0; lane < 4; ++lane)
        if (maximum[lane] > peak)
            peak = maximum[lane];
   #endif
    for (; i < frames; ++i)
    {
        float x = samples[i];
        if constexpr (ApplyGain)
        {
            x *= gains[i];
            output[i] = x;
        }
        const float a = std::abs(x);
        if (a > peak)
            peak = a;
    }
    return peak;
}
} // namespace DAW::lite
