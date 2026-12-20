#include "../../Source/UICore/BubblegumSendGeometry.h"
#include <cmath>
#include <cstdio>
#include <limits>

using namespace DAW::BubblegumGlass;

static_assert(columns(-1.f).hitHalf == 0.f && columns(0.f).erase == 0.f);
static_assert(columns(220.f).hitHalf == 22.f);
static_assert(columns(230.f).erase == 206.f && columns(230.f).knob == 157.f);
static_assert(columns(270.f).sc == 148.f && columns(270.f).knob == 197.f);
static_assert(columns(285.f).knob == 209.5f);
static_assert(columns(300.f).erase - columns(300.f).knob == 54.f);
static_assert(columns(720.f).knob - columns(720.f).sc == 54.f);
static_assert(angleForGain(-1.f) == startAngle && angleForGain(0.f) == startAngle);
static_assert(angleForGain(1.f) == 0.f && angleForGain(2.f) == -startAngle);
static_assert(angleForGain(4.f) == -startAngle);

int main()
{
    // Include fractional widths, small resize intermediates and tablet widths.
    for (int i = 1; i <= 4096 * 4; ++i)
    {
        const float w = i * .25f;
        const auto c = columns(w);
        const float half = c.hitHalf;
        if (half <= 0.f || (w >= 220.f && half != 22.f)
            || c.sc - half < 0.f || c.erase + half > w
            || c.sc + half >= c.knob - half || c.knob + half >= c.erase - half)
        {
            std::fprintf(stderr, "Overlapping or invalid targets at width %.2f\n", w);
            return 1;
        }
    }

    const double expectedStart = -135.0 * std::acos(-1.0) / 180.0;
    float previous = startAngle;
    for (int i = 0; i <= 2048; ++i)
    {
        const float level = i / 1024.f;
        const auto angle = angleForGain(level);
        const auto expected = expectedStart * (1.0 - level);
        if (!std::isfinite(angle) || std::abs(angle - expected) > 0.000001
            || (i > 0 && angle <= previous))
        {
            std::fprintf(stderr, "Incorrect sweep at gain %.6f\n", level);
            return 1;
        }
        previous = angle;
    }
    if (!std::isfinite(angleForGain(std::numeric_limits<float>::quiet_NaN()))) return 1;
    std::puts("Bubblegum Sends geometry passed: 16384 widths and 2049 gain positions");
}
