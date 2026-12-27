#include "../../Builds/VisualStudio2026/ArrangementEditor/WaveformColumnCache.h"
#include <cassert>
#include <iostream>

// Exercise the cache with a sentinel in place of a JUCE rectangle list.
struct Columns
{
    int marker = 0;
    bool isEmpty() const noexcept { return marker == 0; }
    void clear() noexcept { marker = 0; }
    int getNumRectangles() const noexcept { return marker; }
    void swapWith(Columns& other) noexcept { std::swap(marker, other.marker); }
};

int main()
{
    using Cache = ArrangementEditor::WaveformColumnCache<Columns>;
    Cache cache;
    const Cache::Key base{128, 1152, 8000, 2.5, 2800, 46060, 18, 150, 1,
                          43260, 180, 90, 1, 2, false, true};
    auto audio = std::make_shared<int>(1);
    auto draw = [&](const Cache::Key& key, bool expectedHit)
    {
        auto result = cache.acquire(audio, key);
        assert(result.hit == expectedHit && result.columns);
        if (expectedHit) assert(result.columns->marker == 77);
        else assert(result.columns->isEmpty());
        result.columns->marker = 77;
    };

    draw(base, false);
    for (int i = 0; i < 38; ++i) draw(base, true);

    // Reuse only data shared by two equal-scale windows, in either direction.
    {
        Cache pan;
        auto initial = pan.acquire(audio, base);
        initial.columns->marker = 1024;
        auto shifted = base;
        shifted.start += 7;
        shifted.end += 7;
        auto right = pan.acquire(audio, shifted);
        assert(!right.hit && right.previous && right.columns->isEmpty());
        assert(right.previousStart == 128 && right.reuseStart == 135 && right.reuseEnd == 1152);
        right.columns->marker = 1024;
        auto left = pan.acquire(audio, base);
        assert(!left.hit && left.previous && left.columns->isEmpty());
        assert(left.previousStart == 135 && left.reuseStart == 135 && left.reuseEnd == 1152);
        left.columns->marker = 1024;
        shifted.width *= 1.5;
        assert(!pan.acquire(audio, shifted).previous);
    }

    // Every independent source-to-pixel input must invalidate the old geometry.
    auto change = [&](auto mutate)
    {
        auto next = base;
        mutate(next);
        draw(next, false);
        draw(next, true);
        draw(base, false);
    };
    change([] (auto& k) { ++k.start; });
    change([] (auto& k) { --k.end; });
    change([] (auto& k) { k.width *= 2; });
    change([] (auto& k) { k.scale = 3.5; });
    change([] (auto& k) { k.firstSample += 0.25; });
    change([] (auto& k) { k.lastSample -= 0.5; });
    change([] (auto& k) { k.top += 1; });
    change([] (auto& k) { k.bottom += 2; });
    change([] (auto& k) { k.gain = 0.8f; });
    change([] (auto& k) { ++k.length; });
    change([] (auto& k) { ++k.fadeIn; });
    change([] (auto& k) { ++k.fadeOut; });
    change([] (auto& k) { ++k.inCurve; });
    change([] (auto& k) { ++k.outCurve; });
    change([] (auto& k) { k.reversed = true; });
    change([] (auto& k) { k.detail = false; });

    for (int n : { -1, 0, 1, 11, Cache::maxColumns + 1 })
    {
        auto stripe = base;
        stripe.end = stripe.start + n;
        assert(!cache.acquire(audio, stripe).columns);
    }
    draw(base, true);
    assert(!cache.acquire({}, base).columns);
    std::weak_ptr<int> previous = audio;
    audio.reset();
    assert(previous.expired());

    // Same memory address, independent snapshot generations.
    int reused = 0;
    for (int i = 0; i < 2; ++i)
    {
        audio = std::shared_ptr<int>(&reused, [](int*) {});
        draw(base, false);
        draw(base, true);
        audio.reset();
    }

    audio = std::make_shared<int>(7);
    draw(base, false);
    std::array<std::shared_ptr<int>, Cache::capacity> others;
    for (auto& source : others)
    {
        source = std::make_shared<int>(8);
        auto result = cache.acquire(source, base);
        assert(result.columns && !result.hit);
        result.columns->marker = 1;
    }
    for (auto& source : others) assert(cache.acquire(source, base).hit);
    draw(base, false);
    std::cout << "PASS waveform reuse, trim, fades, scale, reverse, source lifetime and eviction\n";
}
