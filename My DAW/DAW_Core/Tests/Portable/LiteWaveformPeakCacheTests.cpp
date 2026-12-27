#include "../../Builds/VisualStudio2026/ArrangementEditor/LiteWaveformPeakCache.h"
#include <cassert>
#include <iostream>

int main()
{
    using Cache = ArrangementEditor::LiteWaveformPeakCache;
    static_assert(sizeof(Cache) <= 132 * 1024);
    Cache cache;
    int address = 7;
    auto source = std::shared_ptr<int>(&address, [](int*) {});
    const Cache::Key key{ 10, 2058, 4096, 0, 8192, 2, false, true };
    auto window = cache.acquire(source, key);
    assert(window.peaks && !window.hit);
    for (int i = 0; i <= 2048; ++i)
        window.peaks[i] = { -float(i), float(i) };
    window = cache.acquire(source, key);
    assert(window.hit);
    for (int i = 0; i <= 2048; ++i)
        assert(window.peaks[i].low == -float(i) && window.peaks[i].high == float(i));

    auto verifyMiss = [&](auto change)
    {
        auto changed = key;
        change(changed);
        auto result = cache.acquire(source, changed);
        assert(result.peaks && !result.hit);
        result = cache.acquire(source, key);
        assert(result.peaks && !result.hit);
    };
    verifyMiss([](auto& k){ ++k.start; });
    verifyMiss([](auto& k){ --k.end; });
    verifyMiss([](auto& k){ ++k.columns; });
    verifyMiss([](auto& k){ ++k.firstSample; });
    verifyMiss([](auto& k){ --k.lastSample; });
    verifyMiss([](auto& k){ ++k.samplesPerColumn; });
    verifyMiss([](auto& k){ k.reversed = true; });
    verifyMiss([](auto& k){ k.detail = false; });
    std::weak_ptr<int> original = source;
    source.reset();
    assert(original.expired());
    source = std::shared_ptr<int>(&address, [](int*) {});
    assert(!cache.acquire(source, key).hit);
    assert(!cache.acquire({}, key).peaks);
    assert(!cache.acquire(source, { 0, 2049, 4096, 0, 8192, 2, false, true }).peaks);
    assert(!cache.acquire(source, { 7, 7, 4096, 0, 8192, 2, false, true }).peaks);
    for (int i = 0; i < 8; ++i)
        assert(!cache.acquire(std::make_shared<int>(i), key).hit);
    assert(!cache.acquire(source, key).hit);
    std::cout << "Lite waveform peak cache passed (" << sizeof(Cache) << " bytes)\n";
}
