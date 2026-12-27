#include "../../My DAW/DAW_Core/Source/SoundEngineCore/PlaybackReadAhead.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace
{
using Cache = DAW::SoundEngine::PlaybackReadAhead;
using Mix = DAW::SoundEngine::ApexClipGainFadeCore;
using Source = Cache::Source;
using Cursor = Cache::Cursor;
constexpr float guard = -1234.5f;
int samplesChecked = 0;

void check(bool ok, int line)
{
    if (ok) return;
    std::fprintf(stderr, "PlaybackReadAhead assertion failed at line %d\n", line);
    std::abort();
}
#define CHECK(x) check((x), __LINE__)

struct PCM
{
    std::array<float, 513> l{}, r{};
    PCM()
    {
        for (int i = 0; i < static_cast<int>(l.size()); ++i)
        {
            l[i] = ((i * 71) % 191 - 95) / 96.f;
            r[i] = ((i * 37) % 257 - 128) / 129.f;
        }
    }
    Source source() const { return {7, l.data(), r.data(), 0, 513, 513,
                                    1.0, 0.713f, 0.21f, 0, 0, 0, 0, false}; }
};

// The previous renderer computes an absolute read plan for each channel and
// sample, then adds into cleared clip scratch. Compare even the sign of zero.
float legacy(const Source& s, int p, int ch)
{
    float value = 0.0f;
    const auto k = s.start + std::llround(static_cast<double>(p) * s.ratio);
    if (k >= s.start && k < s.end)
    {
        float l, r;
        Mix::panGains(s.pan, s.baked, l, r);
        const float fade = Mix::fade(p, static_cast<int>(s.length), s.fadeIn, s.fadeOut,
                                     s.inCurve, s.outCurve);
        value += Mix::mixIdentitySample((ch ? s.right : s.left)[k], s.gain, ch ? r : l, fade);
    }
    return value;
}

void verify(Cache& c, Cursor& cur, std::uint64_t block, const Source& s,
            std::int64_t pos, int n, bool accept = true, bool direct = false)
{
    std::array<float, Cache::maxDirectFrames + 2> out[2];
    for (auto& channel : out) channel.fill(guard);
    const bool read = direct
        ? Cache::readDirect(s, pos, n, out[0].data()+1, out[1].data()+1)
        : c.read(cur, block, s, pos, n, out[0].data()+1, out[1].data()+1);
    CHECK(read == accept);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < static_cast<int>(out[ch].size()); ++i)
        {
            const bool inside = accept && i >= 1 && i <= n;
            const float expected = inside ? legacy(s, static_cast<int>(pos+i-1), ch) : guard;
            if (std::memcmp(&expected, &out[ch][i], sizeof(float)) != 0)
            {
                std::fprintf(stderr, "pos=%lld ch=%d i=%d actual=%a expected=%a\n",
                             static_cast<long long>(pos), ch, i, out[ch][i], expected);
                std::abort();
            }
            samplesChecked += inside;
        }
}

void slices()
{
    PCM pcm;
    Cache c;
    Cursor cur;
    // Include a non-aligned tail, mono, baked stereo, overlapping fades,
    // non-integer source rates, and reads crossing a prepared window.
    constexpr int widths[][10] = {
        {16, 32, 16, 32, 7, 21, 1, 32, 32, 19},
        {64, 32, 64, 64, 64, 96, 33, 21, 1, 95},
        {96, 96, 96, 96, 96, 96, 96, 96, 96, 96},
        {192, 192, 96, 33, 64, 32, 16, 32, 64, 96},
        {64, 192, 192, 65, 64, 32, 16, 32, 64, 96}
    };
    for (const double ratio : {1.0, 48000.0 / 44100.0, 44100.0 / 48000.0, 0.5, 64.0})
        for (int mode = 0; mode < 8; ++mode)
            for (int shape = 0; shape < 4; ++shape)
            {
                auto s = pcm.source();
                s.ratio = ratio;
                s.baked = (mode & 1) != 0;
                if (mode & 2) s.right = s.left;
                s.pan = shape == 3 ? -1.f : shape == 2 ? 1.f : 0.21f;
                if (mode & 4)
                {
                    s.start = 3;
                    s.end = 486;
                    s.fadeIn = 210;
                    s.fadeOut = 375;
                    s.inCurve = shape;
                    s.outCurve = 3 - shape;
                }
                for (const auto& pattern : widths)
                {
                    int pos = 0;
                    for (unsigned b = 0; pos < s.length; ++b)
                    {
                        const int n = std::min(pattern[b % std::size(pattern)], int(s.length) - pos);
                        verify(c, cur, b, s, pos, n);
                        verify(c, cur, b, s, pos, n, true, true);
                        pos += n;
                    }
                }
            }
}

// A render publication may change while its dry file generation, pan and
// even PCM address stay the same. Mix successive small slices of overlapping
// mono vocals and dry stereo bypass, including starts and ends inside a block.
void publishedVocalStack()
{
    constexpr int voices = 16;
    PCM pcm[voices];
    constexpr int widths[] = {1, 17, 32, 64, 48, 96, 192, 240};
    int pos = 0;
    for (int b = 0; pos < 640; ++b)
    {
        const int n = widths[b % std::size(widths)];
        float sum[2][240]{}, expected[2][240]{};
        for (int voice = 0; voice < voices; ++voice)
        {
            const int start = 7 * voice;
            const int offset = std::max(0, pos - start);
            const int dst = std::max(0, start - pos);
            const int count = std::min(n - dst, 513 - offset);
            if (count <= 0) continue;
            auto s = pcm[voice].source();
            s.pan = (voice - 8) / 8.0f;
            s.gain = voice == 3 ? 0.189f : 1.0f;
            s.ratio = voice % 4 ? 1.0 : 44100.0 / 48000.0;
            s.fadeIn = 240; s.fadeOut = 240;
            s.inCurve = 1380; s.outCurve = 2600;
            if ((voice + b) % 5) s.right = s.left;
            // Reuse the exact pointer for a different publication.
            for (float& v : pcm[voice].l) v = -v;
            float l[240]{}, r[240]{};
            CHECK(Cache::readDirect(s, offset, count, l + dst, r + dst));
            for (int i = 0; i < n; ++i)
            {
                sum[0][i] += l[i]; sum[1][i] += r[i];
                if (i >= dst && i < dst + count)
                    for (int ch = 0; ch < 2; ++ch)
                        expected[ch][i] += legacy(s, offset + i - dst, ch);
            }
            samplesChecked += 2 * count;
        }
        CHECK(std::memcmp(sum, expected, sizeof(sum)) == 0);
        pos += n;
    }
    Cache c;
    Cursor cur;
    verify(c, cur, 1, pcm[0].source(), 512, 2, false, true);
    verify(c, cur, 1, pcm[0].source(), 0, Cache::maxDirectFrames + 1, false, true);
}

void edits()
{
    PCM pcm;
    Cache c;
    Cursor cur;
    auto s = pcm.source();
    s.length = 96; s.fadeIn = 41; s.fadeOut = 84;
    const auto edit = [&](auto change)
    {
        verify(c, cur, 1, s, 0, 16);
        auto next = s;
        change(next);
        CHECK(!s.matches(next));
        verify(c, cur, 2, next, 16, 16);
    };
    edit([](Source& a){ a.left = a.right; });
    edit([](Source& a){ a.right = a.left; });
    edit([](Source& a){ a.start = 13; });
    edit([](Source& a){ a.end = 24; });
    edit([](Source& a){ a.length = 87; });
    edit([](Source& a){ a.ratio = 1.75; });
    edit([](Source& a){ a.gain = 0.8125f; });
    edit([](Source& a){ a.pan = -0.46f; });
    edit([](Source& a){ a.fadeIn = 7; });
    edit([](Source& a){ a.fadeOut = 9; });
    edit([](Source& a){ a.inCurve = 2; });
    edit([](Source& a){ a.outCurve = 3; });
    edit([](Source& a){ a.baked = true; });
    edit([&](Source& a){ ++a.generation; pcm.l.fill(0.123f); });

    // Replace PCM at unchanged addresses on a missed block, seek and reset.
    ++s.generation;
    pcm.r.fill(-0.75f);
    verify(c, cur, 4, s, 32, 16);
    pcm.r.fill(0.31f);
    verify(c, cur, 5, s, 0, 16);
    pcm.r.fill(0.25f);
    c.invalidate();
    verify(c, cur, 6, s, 16, 16);
}

void preparedWindow()
{
    PCM pcm;
    Cache c;
    Cursor cur;
    const auto s = pcm.source();
    verify(c, cur, 1, s, 0, 16);
    // Probe with a sentinel inside the source extent. The already prepared
    // samples are consumed without consulting the PCM again until refill.
    const float prepared = legacy(s, 16, 0);
    pcm.l[16] = 1.f;
    std::array<float, 16> left{}, right{};
    CHECK(c.read(cur, 2, s, 16, 16, left.data(), right.data()));
    CHECK(left[0] == prepared && left[0] != legacy(s, 16, 0));
    verify(c, cur, 3, s, 32, 32);
    verify(c, cur, 4, s, 64, 32);
    pcm.l[Cache::window] = -0.87f;
    verify(c, cur, 5, s, Cache::window, 32);
}

void auto64()
{
    PCM pcm;
    Cache c;
    Cursor cur;
    auto s = pcm.source();
    verify(c, cur, 1, s, 0, 64);
    // Simulate the 32-frame remainder delivered immediately after 64.
    const auto tail = legacy(s, 64, 0);
    pcm.l[64] = 1.0f;
    std::array<float, 64> left{}, right{};
    CHECK(c.read(cur, 2, s, 64, 32, left.data(), right.data()));
    CHECK(left[0] == tail && left[0] != legacy(s, 64, 0));

    // A complete protected callback consumes no cache, even with an edit.
    s.pan = -0.3f;
    Cursor full;
    verify(c, full, 3, s, 96, 96);
    CHECK(full.slot == Cache::capacity);

    // A 64-frame endpoint may consume a prepared suffix and fresh PCM
    // within the same slice. Verify the seam and both stereo channels.
    verify(c, cur, 4, s, 192, 64);
    const auto prepared = legacy(s, 256, 1);
    pcm.r[256] = 1.0f;
    CHECK(c.read(cur, 5, s, 256, 64, left.data(), right.data()));
    CHECK(right[0] == prepared && right[0] != legacy(s, 256, 1));
    for (int i = 1; i < 64; ++i)
    {
        CHECK(left[i] == legacy(s, 256 + i, 0));
        CHECK(right[i] == legacy(s, 256 + i, 1));
    }
    // Revalidate gain and PCM generation even on a pending 32-frame tail.
    s.gain *= 0.5f;
    verify(c, cur, 6, s, 320, 64);
    ++s.generation;
    pcm.r.fill(0.125f);
    verify(c, cur, 7, s, 384, 32);
    verify(c, cur, 8, s, 416, 96);
    verify(c, cur, 9, s, 512, 1);
}

void native192()
{
    PCM pcm;
    Cache c;
    Cursor cur;
    auto s = pcm.source();
    verify(c, cur, 1, s, 0, 192);
    CHECK(cur.slot == Cache::capacity);
    // Update samples in place. A direct read must not replay any cached tail.
    pcm.l[192] = 0.25f;
    pcm.r[192] = -0.75f;
    ++s.generation;
    verify(c, cur, 2, s, 192, 192);
    CHECK(cur.slot == Cache::capacity);
    verify(c, cur, 3, s, 384, 129); // direct partial block at the clip end
    verify(c, cur, 4, s, 321, 192);
    verify(c, cur, 5, s, 322, 192, false);
}

void nativeDeliveries()
{
    Cache c;
    std::array<float, 8192> left{}, right{};
    for (int i = 0; i < 8192; ++i)
    {
        left[i] = ((i * 79) % 4093 - 2046) / 2048.f;
        right[i] = ((i * 47) % 2309 - 1154) / 1155.f;
    }
    for (const double ratio : { 1.0, 48000.0 / 44100.0, 44100.0 / 48000.0 })
        for (int mode = 0; mode < 8; ++mode)
        {
            Cursor cur;
            Source s { 1, left.data(), (mode & 1) ? left.data() : right.data(),
                       11, 8179, 8171, ratio, 0.74f, -0.37f,
                       0, 0, 1275, 2600, (mode & 2) != 0 };
            if (mode & 4) { s.fadeIn = 501; s.fadeOut = 1150; }
            std::uint64_t block = 0;
            for (const int n : { 97, 128, 191, 192, 193, 240, 256, 480, 512,
                                 768, 960, 1024, 1536, 2047, 2048 })
            {
                for (auto pos : { 0, 520, int(s.length) - n })
                    verify(c, cur, ++block, s, pos, n);
                CHECK(cur.slot == Cache::capacity);
            }
            verify(c, cur, ++block, s, 0, 2049, false);
            verify(c, cur, ++block, s, s.length - 255, 256, false);
            // A short tail after a direct delivery must not replay old PCM.
            verify(c, cur, ++block, s, 0, 32);
            verify(c, cur, ++block, s, 32, 256);
            verify(c, cur, ++block, s, 288, 13);
        }
}

void capacity()
{
    PCM pcm;
    Cache c;
    std::array<Cursor, Cache::capacity> voices{};
    auto s = pcm.source();
    for (auto& v : voices) verify(c, v, 100, s, 0, 16);
    Cursor extra;
    verify(c, extra, 100, s, 0, 16, false);
    verify(c, extra, 101, s, 0, 16, false);
    for (auto& v : voices) verify(c, v, 101, s, 16, 16);
    // After a skipped block an idle slot can be reassigned. Its old cursor
    // must not claim the new voice's prepared window.
    verify(c, extra, 103, s, 0, 16);
    const auto old = extra.slot;
    verify(c, voices[old], 104, s, 16, 16);
    CHECK(voices[old].slot != old);
    verify(c, extra, 104, s, 16, 16);
}

void boundaries()
{
    PCM pcm;
    Cache c;
    Cursor cur;
    const auto s = pcm.source();
    for (int n : {-1, 0, 2049, 4096}) verify(c, cur, 1, s, 0, n, false);
    verify(c, cur, 1, s, -1, 1, false);
    verify(c, cur, 1, s, 512, 2, false);
    verify(c, cur, 1, s, std::numeric_limits<std::int64_t>::max(), 32, false);
    for (const double ratio : {0.0, -1.0, 64.01, std::numeric_limits<double>::infinity(),
                              std::numeric_limits<double>::quiet_NaN()})
    {
        auto bad = s; bad.ratio = ratio;
        verify(c, cur, 1, bad, 0, 16, false);
    }
    auto bad = s; bad.left = nullptr;
    verify(c, cur, 1, bad, 0, 16, false);
    bad = s; bad.right = nullptr;
    verify(c, cur, 1, bad, 0, 16, false);
    bad = s; bad.start = -1;
    verify(c, cur, 1, bad, 0, 16, false);
    bad = s; bad.end = 0;
    verify(c, cur, 1, bad, 0, 16, false);
    bad = s; bad.fadeIn = -1;
    verify(c, cur, 1, bad, 0, 16, false);
    bad = s; bad.fadeOut = std::numeric_limits<int>::min();
    verify(c, cur, 1, bad, 0, 16, false);
    std::array<float, 16> out{};
    CHECK(!c.read(cur, 1, s, 0, 16, nullptr, out.data()));
    CHECK(!c.read(cur, 1, s, 0, 16, out.data(), nullptr));
    for (float x : out) CHECK(x == 0.0f);
    bad = s; bad.length = std::int64_t(std::numeric_limits<int>::max()) + 1;
    verify(c, cur, 1, bad, 0, 16, false);
    CHECK(cur.slot == Cache::capacity);
    verify(c, cur, 2, s, 512, 1);
}
}

int main()
{
    slices();
    publishedVocalStack();
    edits();
    preparedWindow();
    auto64();
    native192();
    nativeDeliveries();
    capacity();
    boundaries();
    std::printf("APEX_PLAYBACK_READ_AHEAD_PASS channelSamples=%d\n", samplesChecked);
}
