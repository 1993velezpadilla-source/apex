// C++17, no display required.
#include "../../Builds/VisualStudio2026/ArrangementEditor/TimelineTouchPan.h"
#include <cstdio>
#include <limits>

int main()
{
    using Pan = ArrangementEditor::TimelineTouchPan;
    using Point = Pan::Point;
    int checks = 0;
    #define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #x); return 1; } } while (false)
    constexpr Point bounds {2000, 800};
    const auto swipe = [&](double duration)
    {
        Pan p;
        p.begin({224, 250}, {100, 150}, 0);
        p.moved({192, 234});
        auto next = p.target({192, 234}, bounds);
        p.sample(next, duration);
        p.release(duration, 5, 7);
        return p;
    };

    // A fast swipe between presentation ticks still includes the first 32 px.
    // Recording the same real velocities yields the same final resting place.
    Point reference {};
    for (int hz : {24, 30, 60, 90, 120, 144})
    {
        auto p = swipe(32.);
        CHECK(p.coasting());
        Point view {132, 166};
        for (int i = 1; p.coasting() && i <= hz * 3; ++i)
        {
            const Point next = p.advance(view, bounds, 32. + i * 1000. / hz, 5, 7);
            CHECK(next.x >= view.x && next.y >= view.y && next.x <= bounds.x && next.y <= bounds.y);
            view = next;
        }
        CHECK(!p.coasting());
        if (hz == 24) reference = view;
        CHECK(view.x == reference.x && view.y == reference.y);
        CHECK(view.x > 320 && view.y > 235);
    }
    auto slow = swipe(104.);
    auto fast = swipe(16.);
    CHECK(slow.advance({132,166},bounds,120.,5,7).x < fast.advance({132,166},bounds,32.,5,7).x);

    // A delegated clip tap is revoked once either axis leaves tap tolerance.
    Pan p;
    p.begin({100,100},{30,250},0.);
    CHECK(!p.moved({104,105}));
    CHECK(p.moved({107,107}));
    CHECK(p.moved({100,100}));
    p.release(20,5,7);
    CHECK(!p.coasting());

    // Braking on a clip or its controls cannot also select, erase, or mute.
    p.begin({100,100}, {10,0}, 100., true);
    CHECK(!p.mayTap({101,101}));
    p.release(160., 2, 0);
    CHECK(!p.coasting());
    p.begin({100,100}, {10,0}, 160.);
    CHECK(p.mayTap({104,103}));
    CHECK(!p.mayTap({110,100}));
    CHECK(!p.mayTap({100,100}));
    p.begin({100,100}, {10,0}, 200., true);
    CHECK(p.moved({66,100}));
    p.sample({44,0}, 220.);
    p.release(220., 3, 0);
    CHECK(p.coasting());

    // A pinned axis cannot block motion of the other. Reverse one pixel
    // after a long overshoot instead of retracing the entire distance.
    p.begin({100,100}, {30,250}, 0.);
    CHECK(p.moved({500,70}));
    auto edge = p.target({500,70}, bounds);
    CHECK(edge.x == 0 && edge.y == 280);
    auto returned = p.target({499,60},bounds);
    CHECK(returned.x == 1 && returned.y == 290);
    p.sample(returned, 32.);
    p.release(33., 5, 7);
    auto after = p.advance(returned, bounds, 50., 5, 7);
    CHECK(after.x == 0 && after.y > 290 && p.coasting());

    // Any new pointer, wheel, suspension, pinch or different viewport owns
    // the next frame, without a trailing edit or phantom fling.
    for (int cancel : {0,1,2,3,4,5})
    {
        auto s = swipe(25.);
        if (cancel == 0) s.reset();
        if (cancel == 1) s.begin({30,20},{132,166},30.);
        Point view = cancel == 2 ? Point{480,380} : Point{132,166};
        auto next = s.advance(view, bounds, cancel == 3 ? 330. : 42., cancel == 4 ? 6 : 5, cancel == 5 ? 8 : 7);
        CHECK(next.x == view.x && next.y == view.y && !s.coasting());
    }
    p.begin({450,550},{400,120},0.);
    CHECK(p.moved({390,455}));
    p.sample({460,215}, 20.);
    p.release(180., 6, 7);
    CHECK(!p.coasting());

    // A re-anchored pinch tail cannot inherit the first finger's position.
    p.begin({5,7}, {530,44}, 183.);
    CHECK(!p.moved({7,8}));
    p.release(200.,7,8);
    CHECK(!p.coasting());

    constexpr int big = std::numeric_limits<int>::max();
    p.begin({big,100}, {big-10,40}, 100.);
    CHECK(p.moved({-big,20}));
    CHECK(p.target({-big,20},{big,500}).x == big);
    std::printf("Timeline touch pan passed %d checks.\n", checks);
}
