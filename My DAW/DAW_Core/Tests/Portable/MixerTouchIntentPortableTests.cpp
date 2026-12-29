#include "../../Source/UICore/MixerTouchIntent.h"
#include "../../Source/UICore/MobilePanelGeometry.h"
#include "../../Source/UICore/KineticScroll.h"
#include <cstdio>

int main()
{
    using Pan = DAW::mobile::MixerTouchIntent;
    using Mode = Pan::Mode;
    int checks = 0;
    #define VERIFY(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #x); return 1; } } while (false)

    for (bool portrait : { false, true })
        for (int sign : { -1, 1 })
            for (int ms : { 0, 16, 80, 149, 150, 180, 500, 1500 })
            {
                // Neither a slow start nor a direction reversal edits a pan
                // once the contact was a horizontal or diagonal navigation.
                for (int y = -10; y <= 10; ++y)
                {
                    Pan gesture;
                    VERIFY(gesture.move(2, -3, 1, true, portrait) == Mode::pending);
                    VERIFY(gesture.move(11 * sign, y, ms, true, portrait) == Mode::scroll);
                    VERIFY(gesture.move(0, 90, ms + 420, true, portrait) == Mode::scroll);
                    VERIFY(gesture.panDelta(90) == 0);
                    VERIFY(!gesture.cleanTap(0, 0));
                }

                Pan drag;
                const bool intended = !portrait || ms >= Pan::holdMs;
                VERIFY(drag.move(2, sign * 14, ms, true, portrait) == (intended ? Mode::pan : Mode::scroll));
                VERIFY(drag.panDelta(sign * 14) == (intended ? -sign * 7 : 0));
                VERIFY(drag.move(140, sign * 30, ms + 250, true, portrait) == (intended ? Mode::pan : Mode::scroll));
                VERIFY(!drag.cleanTap(0, 0));
                drag.cancel();
                VERIFY(drag.move(45, 0, 900, true, portrait) == Mode::cancelled);
                VERIFY(!drag.cleanTap(0, 0) && drag.panDelta(50) == 0);

                Pan key;
                VERIFY(key.move(14 * sign, 0, ms, false, portrait) == Mode::scroll);
                VERIFY(!key.cleanTap(0, 0));
                Pan stop;
                stop.brake();
                VERIFY(!stop.cleanTap(0, 0));
                VERIFY(stop.move(0, 0, 300, true, portrait) == Mode::scroll);

                Pan tap;
                VERIFY(tap.cleanTap(1, -2));
                VERIFY(!tap.cleanTap(0, 7));
                DAW::mobile::FaderTapPair pair;
                VERIFY(!pair.release(100, 80, 30, tap.cleanTap(1, 1)));
                VERIFY(!pair.release(200, 80, 30, key.cleanTap(0, 0)));
                VERIFY(!pair.release(300, 80, 30, tap.cleanTap(2, 1)));
                VERIFY(pair.release(470, 80, 30, tap.cleanTap(2, 1)));

                DAW::KineticScroll scroll;
                Pan swipe;
                scroll.begin(500., 0.);
                const int direction = 44 * sign;
                VERIFY(swipe.move(portrait ? 1 : direction, portrait ? direction : 1,
                                  23, true, portrait) == Mode::scroll);
                scroll.sample(500. + direction, 23.);
                scroll.release(28.);
                VERIFY(scroll.active());
                const auto moved = scroll.advance(500. + direction, 0., 1000., 44.);
                VERIFY(sign * (moved - (500. + direction)) > 0.);
            }
    using Pinch = DAW::mobile::MixerBankPinch;
    Pinch zoom;
    zoom.begin(100.f, 1.f);
    VERIFY(zoom.move(101.f, 1.f) == 1.f);
    VERIFY(zoom.move(130.f, 1.f) == 1.3f);
    VERIFY(zoom.move(250.f, 1.3f) == Pinch::maximum);
    VERIFY(zoom.move(280.f, Pinch::maximum) == Pinch::maximum);
    VERIFY(zoom.move(274.f, Pinch::maximum) < Pinch::maximum);
    zoom.begin(120.f, 1.f);
    VERIFY(zoom.move(35.f, 1.f) == Pinch::minimum);
    VERIFY(zoom.move(40.f, Pinch::minimum) > Pinch::minimum);
    VERIFY(zoom.move(2.f, 1.f) == 1.f);
    VERIFY(zoom.move(32.f, 1.f) == 1.f);
    VERIFY(zoom.move(33.f, 1.f) == 1.f);
    std::printf("Mixer pan, key and pinch gesture checks passed: %d\n", checks);
}
