#include "../../Source/UICore/MixerRackEye.h"
#include <iostream>

#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "Mixer eye failure on line " << __LINE__ << ": " #condition << "\n"; return 1; \
} } while (false)

int main()
{
    using DAW::graphics::Quality;
    DAW::hardware::MixerRackEye eye;
    eye.resetMotion(0);
    for (int i = 0; i < 10000; ++i)
    {
        CHECK(!eye.step(false, Quality::Low));
        CHECK(eye.openness(Quality::Low) == 1.f);
    }

    for (auto quality : {Quality::High, Quality::Medium})
    {
        eye.resetMotion(0);
        for (int i = 1; i < 32; ++i) CHECK(!eye.step(false, quality));
        CHECK(eye.step(false, quality));
        CHECK(eye.openness(quality) < 1.f);
        // A quality change can cause a paint before the next timer callback.
        CHECK(eye.openness(Quality::Low) == 1.f);
        CHECK(eye.step(false, Quality::Low));
        CHECK(!eye.step(false, Quality::Low));
        CHECK(eye.step(true, Quality::Low));
        CHECK(eye.openness(Quality::Low) == 0.f);
        eye.resetMotion(37);
        for (int i = 0; i < 512; ++i)
        {
            CHECK(!eye.step(true, quality));
            CHECK(eye.openness(quality) == 0.f);
        }
        CHECK(eye.step(false, Quality::Low));
        CHECK(eye.openness(Quality::Low) == 1.f);
        CHECK(!eye.step(false, Quality::Low));
    }
    std::cout << "Mixer eye passed 10000 Low ticks, bypass, restore and quality transitions.\n";
}
