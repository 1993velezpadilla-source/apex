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

using juce::apexAndroidProfile::graphicsPolicy;

static_assert(graphicsPolicy(2048, false).reducedAnimation);
static_assert(graphicsPolicy(2048, false).compactTiles);
static_assert(graphicsPolicy(2049, false).compactTiles);
static_assert(!graphicsPolicy(2049, false).reducedAnimation);
static_assert(graphicsPolicy(4008348 / 1024, false).compactTiles); // API 33 four-GiB AVD
static_assert(graphicsPolicy(4096, false).compactTiles);
static_assert(!graphicsPolicy(4096, false).reducedAnimation);
static_assert(!graphicsPolicy(4097, false).compactTiles);
static_assert(!graphicsPolicy(0, false).compactTiles);
static_assert(!graphicsPolicy(-1, false).compactTiles);
static_assert(graphicsPolicy(8192, true).compactTiles);
static_assert(graphicsPolicy(8192, true).reducedAnimation);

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
    // A 1080 x 2400 splash, followed by an isolated control repaint in
    // the top left corner. These are ARGB comparison bytes and invalidated
    // texture pixels, not total resident memory or the cost of every frame.
    const auto coldShadowBytes = [](bool compact)
    {
        int bytes = 0;
        for (int x = 0; x < 1080; x += tileEdge)
            for (int y = 0; y < 2400; y += tileHeight(compact, x, y))
                if (compareExposedTile(compact, false, false, x, y))
                    bytes += 4 * std::min(tileEdge, 1080 - x)
                               * std::min(tileHeight(compact, x, y), 2400 - y);
        return bytes;
    };
    constexpr bool compact4GiB = graphicsPolicy(4096, false).compactTiles;
    assert(coldShadowBytes(false) == 10368000);
    assert(coldShadowBytes(compact4GiB) == 4755456);
    static_assert(tileEdge * tileHeight(compact4GiB, 0, 0) == 73728);
    static_assert(tileEdge * tileHeight(false, 0, 0) == 147456);
    std::printf("4 GiB launch comparison bytes: %d -> %d, single control tile: %d -> %d pixels\n",
                coldShadowBytes(false), coldShadowBytes(compact4GiB),
                tileEdge * tileHeight(false, 0, 0), tileEdge * tileHeight(compact4GiB, 0, 0));
    std::puts("128 screen grids covered without holes or excess storage");
    std::puts("Android memory profile: 22 threshold and fallback checks passed");
}
