#include "../../Source/UICore/MixerSendDial.h"
#include "../../Source/UICore/SendTouchGesture.h"
#include <cassert>
#include <cstdio>

int main()
{
    using namespace DAW::MixerSendDial;
    assert(gainAfterDrag(1.f, -100.f) == .5f);
    assert(gainAfterDrag(1.f, 1000.f) == 2.f);
    assert(gainAfterDrag(1.f, -1000.f) == 0.f);
    assert(decibels(0.f) < 0.f && std::isinf(decibels(0.f)));
    assert(std::abs(decibels(.5f) + 6.0206f) < .0001f);
    assert(decibels(1.f) == 0.f);
    assert(std::abs(decibels(2.f) - 6.0206f) < .0001f);
    for (const float initial : {0.f,.1f,.5f,1.f,1.685f,2.f})
        for (int available=20; available<=430; ++available)
        {
            const float room = float(available);
            assert(touchGain(initial,0.f,room,room) == initial);
            assert(touchGain(initial,-room,room,room) == 0.f);
            assert(touchGain(initial,room,room,room) == 2.f);
            float value = 0.f;
            for (int y=-available; y<=available; ++y)
            {
                const float next = touchGain(initial,float(y),room,room);
                assert(value <= next && next <= 2.f);
                value = next;
            }
        }
    int cases = 0;
    for (int width = 140; width < 2048; width += 3)
        for (int height : {0, 31, 38, 54, 76, 104})
            for (float left : {0.f, 44.f, 92.f})
                for (float right : {0.f, 44.f, 92.f})
                {
                    Lane lane {left, float(width)-right, 8.f, float(height)};
                    float previous = float(width) + 42.f;
                    for (float x = float(width)-65.f; x >= 0.f; x -= 50.f)
                    {
                        const auto d = lane.place(x, 1.f);
                        if (d.radius == 0.f) { assert(d.x == x && d.y == 1.f); continue; }
                        assert(d.x + Lane::touch <= width - right && d.x - Lane::touch >= left);
                        assert(d.y - d.radius >= 8.f && d.y + d.radius <= 8.f + height);
                        assert(previous - d.x >= 42.f);
                        previous = d.x;
                    }
                    ++cases;
                }

    using Gesture = DAW::SendTouchGesture;
    for (const auto touch : {false,true})
    {
        Gesture g;
        assert(g.begin(1, 50, 50, true, touch));
        assert(!g.move(2, 50, 0));
        assert(g.move(1, 85, 51) && !g.adjusting());
        assert(g.move(1, 50, 80) && !g.adjusting());
        assert(!g.mayActivate(g.release(1,50,50), false));
        assert(g.begin(1,50,50,true,touch));
        assert(g.move(1,51,40) && g.adjusting());
        assert(gainAfterDrag(1.f, -float(g.deltaY(40))) > 1.f);
        assert(!g.mayActivate(g.release(1,51,40), false));
        assert(g.begin(1,50,50,true,touch));
        assert(g.mayActivate(g.release(1,50,50), false));
    }
    std::printf("PASS %d lanes, dB, percentage gain and pointer intent\n", cases);
}
