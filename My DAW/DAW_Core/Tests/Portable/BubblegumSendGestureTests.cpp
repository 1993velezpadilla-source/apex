// c++ -std=c++17 -Wall -Wextra -Werror BubblegumSendGestureTests.cpp -o gestures && ./gestures
#include "../../Source/UICore/SendTouchGesture.h"
#include <cstdio>
#include <cstdlib>

using Gesture = DAW::SendTouchGesture;
using Release = Gesture::Release;
static int checks = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); std::abort(); } } while (false)

static void exercise(bool touch, bool knob)
{
    Gesture g;
    const int threshold = touch ? (knob ? 5 : 7) : 3;
    const auto start = [&] {
        CHECK(g.begin(4, 50, 50, knob, touch));
        CHECK(g.level() == knob && g.active() && !g.adjusting() && !g.moved());
    };
    const auto end = [&](int x, int y, bool activate) {
        const auto r = g.release(4, x, y);
        CHECK(!g.active());
        CHECK(g.mayActivate(r, false) == activate);
        CHECK(!g.mayActivate(r, true));
        CHECK(g.release(4, x, y) == Release::Ignore);
    };

    start();
    CHECK(g.move(4, 50, 50 + threshold - 1));
    CHECK(!g.adjusting() && !g.moved());
    end(50, 50, true);
    start();
    end(50, 50 + threshold, false); // no intermediate drag event
    start();
    CHECK(!g.begin(5, 50, 50, knob, touch));
    CHECK(!g.move(4, 50, 40) && !g.adjusting());
    CHECK(g.release(5, 50, 50) == Release::Ignore);
    end(50, 50, false);

    for (int y = -12; y <= 12; ++y)
        for (int x = -12; x <= 12; ++x)
        {
            start();
            CHECK(g.move(4, 50 + x, 50 + y));
            const bool moved = x * x + y * y >= threshold * threshold;
            const bool level = moved && knob && y * y >= x * x;
            CHECK(g.moved() == moved && g.adjusting() == level);
            CHECK(g.deltaY(50 + y) == y);
            CHECK(g.move(4, 50, 50)); // jitter, reversal, returning to the original value
            CHECK(g.moved() == moved && g.adjusting() == level);
            end(50, 50, !moved);
        }

    start();
    CHECK(g.move(4, 130, 50) && !g.adjusting()); // horizontal swipe locks out level edits
    CHECK(g.move(4, 50, 120) && !g.adjusting());
    end(50, 50, false);
    start();
    CHECK(g.move(4, 50, -150) && g.adjusting() == knob);
    CHECK(g.move(4, 130, 50) && g.adjusting() == knob);
    CHECK(!g.begin(12, 0, 0, true, touch));
    CHECK(!g.adjusting() && !g.move(4, 50, 400));
    end(50, 50, false);
}

int main()
{
    exercise(false, false);
    exercise(false, true);
    exercise(true, false);
    exercise(true, true);
    std::printf("Bubblegum send input: %d checks passed\n", checks);
}
