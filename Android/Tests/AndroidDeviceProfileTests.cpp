#include "../Source/ApexAndroidDeviceProfile.h"
#include <cstdio>
#include <algorithm>
#include <cassert>
#include <cstdint>

using juce::apexAndroidProfile::lowMemoryClass;

static_assert(lowMemoryClass(2013352 / 1024, false)); // API 33 two-core AVD
static_assert(lowMemoryClass(1024, false));
static_assert(lowMemoryClass(2048, false));
static_assert(!lowMemoryClass(2049, false));
static_assert(!lowMemoryClass(3072, false));
static_assert(!lowMemoryClass(12288, false));
static_assert(!lowMemoryClass(0, false));
static_assert(!lowMemoryClass(-1, false));
static_assert(lowMemoryClass(0, true));
static_assert(lowMemoryClass(3072, true)); // OS explicitly classified as low RAM

int main()
{
    using namespace juce::apexAndroidProfile;
    static_assert(compareExposedTile(false, false, false, 768, 1920));
    static_assert(!compareExposedTile(true, false, false, 768, 1920)); // launch
    static_assert(compareExposedTile(true, true, false, 768, 1920)); // footer
    static_assert(compareExposedTile(true, false, true, 768, 1920)); // overlay
    static_assert(compareExposedTile(true, true, true, 768, 1920)); // pan
    for (auto width : {1, 383, 384, 385, 720, 1080, 1920, 2400})
        for (auto height : {1, 191, 192, 193, 384, 481, 1080, 2400})
            for (bool compact : {false, true})
            {
                std::int64_t pixels = 0, compared = 0;
                for (int x = 0; x < width; x += tileEdge)
                    for (int y = 0; y < height;)
                    {
                        const int step = tileHeight(compact, x, y);
                        assert(step == (compact && (x < 384 || y < 384) ? 192 : 384));
                        const int h = std::min(height - y, step);
                        const int area = std::min(width - x, tileEdge) * h;
                        pixels += area;
                        if (compareExposedTile(compact, false, false, x, y))
                            compared += area;
                        assert(compareExposedTile(compact, true, false, x, y));
                        assert(compareExposedTile(compact, false, true, x, y));
                        y += h;
                    }
                assert(pixels == width * height);
                const int omitted = std::max(0, width - 384) * std::max(0, height - 384);
                assert(compared == pixels - (compact ? omitted : 0));
            }
    std::puts("128 screen grids covered without holes or excess storage");
    std::puts("Android memory profile: 10 threshold and fallback checks passed");
}
