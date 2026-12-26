#include "../../My DAW/DAW_Core/Source/AudioEngineCore/ClipPreviewRaster.h"
#include <cstdio>
#include <vector>

namespace raster = DAW::ClipPreviewRaster;
constexpr int full = 16384;
static_assert(raster::width(430, full) * raster::height * 4 == 2 * 1024 * 1024);
static_assert(raster::width(2400, full) * raster::height * 4 == 4 * 1024 * 1024);
static_assert(raster::width(430, 1) == 1);

int main()
{
    int checks = 0;
    for (int count : {1, 3, 255, 257, 4093, 16001, full})
    {
        // Guards simulate trimming the source to an interior range.
        std::vector<float> low(count + 2, -1000.f), high(count + 2, 1000.f);
        for (int i = 1; i <= count; ++i)
        {
            low[i] = -(i % 29) / 29.f;
            high[i] = (i % 23) / 23.f;
        }
        low[1] = -3.f;
        high[count] = 3.f;
        for (int panel : {1, 126, 430, 643, 1024, 1600, 4096})
        for (bool reversed : {false, true})
        {
            const int w = raster::width(panel, count);
            if (w < 1 || w > count || w > raster::maxWidth) return 1;
            const auto gain = [](int i, int n) { return float(i + 1) / n; };
            // Reduce an independent full-resolution, already faded reference.
            std::vector<raster::Peak> expected(w, {0.f, 0.f});
            for (int i = 0; i < count; ++i)
            {
                const int index = reversed ? count - i : i + 1;
                auto& bucket = expected[((i + 1) * w - 1) / count];
                bucket.low = std::min(bucket.low, low[index] * gain(i, count));
                bucket.high = std::max(bucket.high, high[index] * gain(i, count));
            }
            for (int x = 0; x < w; ++x)
            {
                const auto peak = raster::sample(low.data() + 1, high.data() + 1, count,
                                                 x, w, reversed, gain);
                if (peak.low != expected[x].low || peak.high != expected[x].high) return 2;
                ++checks;
            }
        }
    }
    std::printf("%d waveform columns match reduced full-resolution reference\n", checks);
}
