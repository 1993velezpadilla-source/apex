// C++17, no display or audio hardware required.
#include "../../Source/MeteringCore/MixerPeakCore.h"
#include <cstdio>
#include <limits>

int main()
{
    using DAW::MixerPeakEnvelope;
    using DAW::MixerPeakWindow;
    int checks = 0;
    #define VERIFY(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #x); return 1; } } while (false)
    MixerPeakWindow window;
    float left = 0.f, right = 0.f, seconds = 0.f;
    VERIFY(!window.consume(left, right, seconds));
    window.push(0.f, 0.f, .1f);
    VERIFY(window.consume(left, right, seconds) && left == 0.f && right == 0.f);
    window.push(.75f, .1f, .02f);
    window.push(std::numeric_limits<float>::infinity(), 1.25f, .02f);
    window.push(.2f, std::numeric_limits<float>::quiet_NaN(), .02f);
    VERIFY(window.maximum() == 1.25f);
    VERIFY(window.consume(left, right, seconds) && left == .75f && right == 1.25f);
    VERIFY(!window.consume(left, right, seconds) && window.maximum() == 0.f);

    for (int hz : { 15, 24, 30, 60, 90, 120, 144 })
    {
        MixerPeakEnvelope state;
        const float delta = 1.f / hz;
        state.advance(delta, true, 1.f, 0.f);
        VERIFY(state.level == 1.f && state.peak == 1.f);
        for (int i = 0; i < hz; ++i)
            state.advance(delta, true, 0.f, 0.f);
        VERIFY(std::abs(20.f * std::log10(state.level) + 32.f) < .001f);
        VERIFY(std::abs(20.f * std::log10(state.peak) + 5.25f) < .001f);
        state.advance(10.f, false, 0.f, 0.f);
        VERIFY(state.level == 0.f && state.peak == 0.f);
        state.advance(delta, true, .0002f, 0.f);
        VERIFY(state.level == .0002f);
        state.advance(delta, true, 1.75f, 0.f);
        VERIFY(state.level == 1.75f && state.peak == 1.75f);

        // A UI frame that falls between large callbacks is not silence.
        for (double rate : { 44100., 48000., 96000., 192000. })
            for (int frames : { 16, 32, 64, 96, 128, 192, 256, 512, 1024, 2048, 4096, 8192 })
            {
                double next = 0.;
                MixerPeakEnvelope l, r;
                for (int i = 0; i < hz * 2; ++i)
                {
                    const auto now = (double)i / hz;
                    while (next <= now)
                    {
                        window.push(.35f, .0005f, (float)(frames / rate));
                        next += frames / rate;
                    }
                    const bool fresh = window.consume(left, right, seconds);
                    l.advance(delta, fresh, left, seconds);
                    r.advance(delta, fresh, right, seconds);
                    VERIFY(l.level == .35f && l.peak == .35f);
                    VERIFY(r.level == .0005f && r.peak == .0005f);
                }
                l.advance(delta, true, 0.f, seconds);
                VERIFY(l.level < .35f && l.peak == .35f);
                r.advance(10.f, false, 0.f, seconds);
                VERIFY(r.level == 0.f && r.peak == 0.f);
            }
    }
    std::printf("Mixer peak delivery and release passed %d checks.\n", checks);
}
