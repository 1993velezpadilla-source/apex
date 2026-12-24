// c++ -std=c++17 -O2 -Wall -Wextra -Werror FXAndSendTouchCaptureTests.cpp -o fx-touch && ./fx-touch
#include "../../Source/UICore/FxPanelInteractionCore.h"
#include "../../Source/UICore/SendTouchGesture.h"
#include <cstdio>
#include <cstdlib>

int main()
{
    using namespace DAW::fxpanel;
    int checks = 0;
    auto expect = [&](bool pass)
    {
        ++checks;
        if (!pass)
        {
            std::fprintf(stderr, "Failed check %d\n", checks);
            std::exit(1);
        }
    };

    for (bool touch : { true, false })
        for (int finger = 0; finger < 16; ++finger)
        {
            Contact press;
            DAW::SendTouchGesture header;
            expect(!press.begin(-1, touch));
            expect(press.begin(finger, touch));
            expect(header.begin(finger, 20, 20, false, touch));
            for (int other = 0; other < 16; ++other)
            {
                expect(!press.begin(other, touch));
                expect(!press.release(other, !touch));
                expect(!header.owns(other, !touch));
                if (other == finger) continue;
                expect(!press.release(other, touch));
                expect(!header.owns(other, touch));
            }
            expect(press.owns(finger, touch));
            expect(header.owns(finger, touch));
            expect(header.move(finger, 34, 20));
            const auto up = header.release(finger, 20, 20);
            expect(!header.mayActivate(up, false));
            expect(press.release(finger, touch));
            expect(!press.release(finger, touch));
            expect(press.begin(finger, touch));
            press.clear();
            expect(!press.release(finger, touch));
        }

    for (auto hit : {Target::Bypass, Target::Body, Target::Handle, Target::Mix, Target::Menu})
        for (int ms : {40, 380, 401, 1000})
            for (int x : {0, -40, 40})
                for (int y : {0, -30, 30})
                {
                    TouchGesture gesture;
                    gesture.begin(hit, true);
                    expect(!gesture.canTap(hit, 0));
                    const auto motion = gesture.update(float(x), float(y), ms);
                    expect(motion == (x == 0 && y == 0 ? Motion::Pending : Motion::Scroll));
                    expect(gesture.update(100, 0, 1300) == Motion::Scroll);
                    expect(!gesture.canTap(hit, 0));
                }

    TouchGesture gesture;
    gesture.begin(Target::Mix);
    expect(gesture.update(45, 2, 40) == Motion::Pending);
    expect(gesture.update(4, -8, 60) == Motion::Mix);
    expect(gesture.update(500, 0, 120) == Motion::Mix);
    expect(wetAfterDrag(.5f, -45.f) == .75f);
    expect(wetAfterDrag(.5f, 45.f) == .25f);
    expect(wetAfterDrag(.5f, 0.f) == .5f);
    expect(wetAfterDrag(.5f, -400.f) == 1.f);
    expect(wetAfterDrag(.5f, 400.f) == 0.f);
    gesture.begin(Target::Handle);
    expect(gesture.update(0, 21, 450) == Motion::Reorder);
    gesture.begin(Target::Handle);
    expect(gesture.update(0, 21, 40) == Motion::Scroll);
    expect(gesture.update(0, 70, 520) == Motion::Scroll);
    std::printf("FX and Sends capture passed %d checks.\n", checks);
}
