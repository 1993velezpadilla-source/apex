#pragma once
#include "TouchNavigationMath.h"
#include "../../../Source/UICore/KineticScroll.h"

namespace ArrangementEditor
{
// One finger owns a screen-space anchor from DOWN, even if its first MOVE
// and UP fall between display frames. JUCE's vblank remains the only clock.
class TimelineTouchPan
{
public:
    struct Point { int x, y; };

    void begin(Point down, Point view, double now, bool brake = false) noexcept
    {
        reset();
        brakeOnly = brake;
        anchor = down;
        origin = view;
        x.begin(view.x, now);
        y.begin(view.y, now);
    }

    bool moved(Point finger) noexcept
    {
        if (!dragged && !TouchNavigationMath::withinTapSlop(
                anchor.x, anchor.y, finger.x, finger.y))
            dragged = true;
        return dragged;
    }

    bool mayTap(Point finger) noexcept
    {
        return !brakeOnly && !moved(finger);
    }

    Point target(Point finger, Point limits) noexcept
    {
        // Discard excess motion against a hard edge so reversing direction
        // scrolls immediately. Each axis remains independent.
        const Point next {
            TouchNavigationMath::panPosition(origin.x, double(finger.x) - anchor.x, limits.x),
            TouchNavigationMath::panPosition(origin.y, double(finger.y) - anchor.y, limits.y)
        };
        if (next.x == 0 || next.x >= limits.x)
        {
            anchor.x = finger.x;
            origin.x = next.x;
        }
        if (next.y == 0 || next.y >= limits.y)
        {
            anchor.y = finger.y;
            origin.y = next.y;
        }
        return next;
    }

    void sample(Point actual, double now) noexcept
    {
        x.sample(actual.x, now);
        y.sample(actual.y, now);
    }

    void release(double now, int clickCount, int wheelCount) noexcept
    {
        if (!dragged) return reset();
        clicks = clickCount;
        wheels = wheelCount;
        x.release(now);
        y.release(now);
    }

    bool coasting() const noexcept { return x.active() || y.active(); }

    Point advance(Point actual, Point limits, double now, int clickCount, int wheelCount) noexcept
    {
        if (clickCount != clicks || wheelCount != wheels)
        {
            reset();
            return actual;
        }
        return { int(std::lround(x.advance(actual.x, 0, limits.x, now))),
                 int(std::lround(y.advance(actual.y, 0, limits.y, now))) };
    }

    void reset() noexcept { *this = {}; }

private:
    Point anchor{}, origin{};
    DAW::KineticScroll x, y;
    bool dragged = false, brakeOnly = false;
    int clicks = 0, wheels = 0;
};
}
