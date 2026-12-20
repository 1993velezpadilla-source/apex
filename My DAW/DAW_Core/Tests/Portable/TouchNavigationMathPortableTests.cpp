// Build standalone on any C++17 compiler:
// c++ -std=c++17 -Wall -Wextra -Werror TouchNavigationMathPortableTests.cpp -o touch-tests && ./touch-tests
#include "../../Builds/VisualStudio2026/ArrangementEditor/TouchNavigationMath.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/ArrangementHorizontalRingCore.h"
#include "../../Source/UICore/BeatMakingFeaturePolicy.h"
#include "../../Source/UICore/KineticScroll.h"

// Audio-first release invariant: UI code must retain but must not expose
// Piano Roll until the explicit future beat-making feature update.
static_assert(!DAW::BeatMakingFeaturePolicy::kPianoRollEnabled,
              "Current APEX release must not enable the Piano Roll");

#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>

using ArrangementEditor::TouchNavigationMath;
using ArrangementEditor::ArrangementHorizontalRingCore;

// Kinetic scrolling samples only positions already applied by the gesture
// owner. Replay the same swipe through integer viewports at different rates.
static void checkKineticScroll()
{
    using DAW::KineticScroll;
    const auto flick = [](double from, double to)
    {
        KineticScroll scroll;
        scroll.begin(from, 0);
        scroll.sample((from + to) * .5, 16);
        scroll.sample(to, 32);
        scroll.release(36);
        return scroll;
    };
    for (const double hz : {30., 60., 90., 120., 144.})
    {
        auto scroll = flick(100, 132);
        double x = 132;
        for (int tick = 1; tick < 3 * hz && scroll.active(); ++tick)
        {
            const double next = std::round(scroll.advance(x, 0, 1000, 36 + tick * 1000. / hz));
            assert(next >= x && next <= 1000);
            x = next;
        }
        assert(!scroll.active() && x == 369);
    }
    // Both hard stops, a viewport that no longer scrolls and new input.
    auto s = flick(100, 132);
    assert(s.advance(132, 0, 135, 52) == 135 && !s.active());
    s = flick(36, 4);
    assert(s.advance(4, 0, 200, 52) == 0 && !s.active());
    s = flick(100, 132);
    assert(s.advance(132, 0, 0, 52) == 0 && !s.active());
    s = flick(100, 132);
    s.begin(132, 40);
    assert(!s.active() && s.advance(132, 0, 1000, 52) == 132);
    s = flick(100, 132);
    s.stop();
    assert(!s.active() && s.advance(132, 0, 1000, 52) == 132);
    // Jitter, stationary lift, old frame, or another navigation wins.
    assert(!flick(100, 108).active());
    s.begin(100, 0);
    s.sample(128, 20);
    s.sample(128, 90);
    s.release(105);
    assert(!s.active());
    s = flick(100, 132);
    assert(s.advance(132, 0, 1000, 400) == 132 && !s.active());
    s = flick(100, 132);
    assert(s.advance(250, 0, 1000, 52) == 250 && !s.active());
    // Reversal, very long projects and fractional positions.
    s.begin(100, 0);
    s.sample(140, 20);
    s.sample(125, 32);
    s.release(35);
    assert(s.advance(125, 0, 1000, 50) < 125);
    const double start = 1.e10 + .375;
    s = flick(start, start + 32);
    assert(s.advance(start + 32, start, start + 500, 52) > start + 47);
}

int main()
{
    checkKineticScroll();
    // Horizontal timeline ring regression: retained pixels NEVER move to a
    // new image-memory address when X scrolls. Exercise both directions, tiny
    // touch deltas, halo crossings, big flings, and multiple full rotations.
    static_assert(ArrangementHorizontalRingCore::advance(0, 9, 8) == 1);
    static_assert(ArrangementHorizontalRingCore::advance(1, -2, 8) == 7);
    static_assert(ArrangementHorizontalRingCore::advance(3, 18, 8) == 5);
    static_assert(ArrangementHorizontalRingCore::advance(0, 999999, 0) == 0);
    static_assert(ArrangementHorizontalRingCore::seamOffset(3, 8) == 5);
    static_assert(ArrangementHorizontalRingCore::storageX(105, 100, 3, 8) == 0);
    {
        constexpr int capacity = 91;
        int frameX = 120;
        int ringX = 0;
        int stored[capacity];
        for (int x = frameX; x < frameX + capacity; ++x)
            stored[ArrangementHorizontalRingCore::storageX(x, frameX, ringX, capacity)] = x;

        for (const int delta : { 1, 1, 7, 16, 30, 22, 33, -1, -2, -5, -38,
                                 -51, 89, 1000, -1100, 0, 2, 3, -8 })
        {
            const int oldFrameX = frameX;
            const int nextFrameX = frameX + delta;
            const int nextRingX = ArrangementHorizontalRingCore::advance(
                ringX, delta, capacity);
            const int intersectionStart = std::max(oldFrameX, nextFrameX);
            const int intersectionEnd = std::min(oldFrameX + capacity,
                                                 nextFrameX + capacity);
            for (int x = intersectionStart; x < intersectionEnd; ++x)
            {
                const int oldStorage = ArrangementHorizontalRingCore::storageX(
                    x, oldFrameX, ringX, capacity);
                const int newStorage = ArrangementHorizontalRingCore::storageX(
                    x, nextFrameX, nextRingX, capacity);
                assert(oldStorage == newStorage);
                assert(stored[newStorage] == x);
            }
            frameX = nextFrameX;
            ringX = nextRingX;
            const int seamX = frameX
                + ArrangementHorizontalRingCore::seamOffset(ringX, capacity);
            for (int x = frameX; x < frameX + capacity; ++x)
            {
                const int physical = ArrangementHorizontalRingCore::storageX(
                    x, frameX, ringX, capacity);
                assert(physical >= 0 && physical < capacity);
                assert((x < seamX) == (physical >= ringX) || ringX == 0);
                if (x < intersectionStart || x >= intersectionEnd)
                    stored[physical] = x; // raster the entering stripe
                assert(stored[physical] == x);
            }
        }
    }


    // A short phone pan and an interrupted fling must restore full-detail
    // waveform paint without a structural renderer rebuild. A stationary
    // tap or an ongoing fling must not schedule that extra repaint.
    assert(TouchNavigationMath::followHorizontalPan(100.f, 164.f, 0.6f) == 164.f);
    assert(TouchNavigationMath::followHorizontalPan(164.f, 90.f, 0.6f) == 90.f);
    assert(std::abs(TouchNavigationMath::followHorizontalPan(100.f, 101.f, 0.6f) - 100.4f) < 0.001f);
    // An input step of one logical pixel per display frame used to
    // alternate between holding still and jumping two pixels. Reproduce the
    // actual Point::toInt truncation and cover both drag directions.
    for (const int refreshRate : { 60, 90, 120 })
    {
        const auto retained = static_cast<float>(std::pow(0.6, 60.0 / refreshRate));
        for (const int direction : { -1, 1 })
        {
            constexpr float start = 200.55f;
            float legacy = start, smooth = start;
            int legacyPosition = 1000, smoothPosition = 1000;
            int holds = 0, jumps = 0;
            for (int frame = 1; frame <= 200; ++frame)
            {
                const float observed = start + static_cast<float>(direction * frame);
                legacy = TouchNavigationMath::followHorizontalPan(legacy, observed, retained);
                smooth = TouchNavigationMath::smoothTouchPan(smooth, observed, retained);
                const int oldNext = TouchNavigationMath::panPosition(
                    1000, static_cast<int>(legacy) - static_cast<int>(start), 4000);
                const int newNext = TouchNavigationMath::panPosition(
                    1000, static_cast<int>(smooth) - static_cast<int>(start), 4000);
                if (frame > 40)
                {
                    holds += oldNext == legacyPosition;
                    jumps += std::abs(oldNext - legacyPosition) == 2;
                    assert(newNext - smoothPosition == -direction);
                }
                legacyPosition = oldNext;
                smoothPosition = newNext;
            }
            assert(holds == 80 && jumps == 80);
        }
    }
    static_assert(TouchNavigationMath::touchPanNeedsDetailRepaint(true, false));
    static_assert(!TouchNavigationMath::touchPanNeedsDetailRepaint(false, false));
    static_assert(!TouchNavigationMath::touchPanNeedsDetailRepaint(true, true));
    static_assert(!TouchNavigationMath::touchPanNeedsDetailRepaint(false, true));

    // Two-finger pan at a hard viewport boundary must not request a
    // redundant setViewPosition or switch waveforms to low-detail paint.
    // Genuine motion on either axis still needs the viewport update.
    static_assert(!TouchNavigationMath::touchPanChangesViewport(0, 0, 0, 0));
    static_assert(TouchNavigationMath::touchPanChangesViewport(0, 0, 1, 0));
    static_assert(TouchNavigationMath::touchPanChangesViewport(0, 0, 0, 1));
    static_assert(TouchNavigationMath::touchPanChangesViewport(400, 200, 399, 200));
    assert(!TouchNavigationMath::touchPanChangesViewport(0, 0,
        TouchNavigationMath::panPosition(0, 40.0, 400),
        TouchNavigationMath::panPosition(0, 60.0, 200)));
    assert(!TouchNavigationMath::touchPanChangesViewport(400, 200,
        TouchNavigationMath::panPosition(400, -40.0, 400),
        TouchNavigationMath::panPosition(200, -60.0, 200)));
    assert(TouchNavigationMath::touchPanChangesViewport(400, 100,
        TouchNavigationMath::panPosition(400, -40.0, 400),
        TouchNavigationMath::panPosition(100, 20.0, 200)));

    // One-finger screen-anchored drags use the same viewport-change guard.
    // Dragging outward from either hard edge must not downgrade waveforms,
    // but diagonal movement along a free axis must still be applied.
    assert(!TouchNavigationMath::touchPanChangesViewport(0, 0,
        TouchNavigationMath::panPosition(0, 32.0, 640),
        TouchNavigationMath::panPosition(0, 18.0, 300)));
    assert(!TouchNavigationMath::touchPanChangesViewport(640, 300,
        TouchNavigationMath::panPosition(640, -30.0, 640),
        TouchNavigationMath::panPosition(300, -25.0, 300)));
    assert(TouchNavigationMath::touchPanChangesViewport(640, 120,
        TouchNavigationMath::panPosition(640, -30.0, 640),
        TouchNavigationMath::panPosition(120, 25.0, 300)));
    assert(!TouchNavigationMath::touchPanChangesViewport(150, 120,
        TouchNavigationMath::panPosition(150, 0.2, 640),
        TouchNavigationMath::panPosition(120, -0.2, 300)));

    // At an edge, a 60 Hz fling must stop immediately instead of spending
    // hundreds of deceleration ticks repainting an unmoving viewport.
    // A diagonal fling must preserve motion on the unblocked axis.
    static_assert(TouchNavigationMath::inertiaVelocityAfterMove(80.0, 0, 0) == 0.0);
    static_assert(TouchNavigationMath::inertiaVelocityAfterMove(-80.0, 1000, 1000) == 0.0);
    static_assert(TouchNavigationMath::inertiaVelocityAfterMove(80.0, 200, 160) == 80.0);
    static_assert(TouchNavigationMath::inertiaVelocityAfterMove(-40.0, 200, 240) == -40.0);
    static_assert(TouchNavigationMath::inertiaVelocityAfterMove(0.4, 200, 200) == 0.0);
    assert(TouchNavigationMath::inertiaVelocityAfterMove(
        90.0, 0, TouchNavigationMath::panPosition(0, 90.0, 1000)) == 0.0);
    assert(TouchNavigationMath::inertiaVelocityAfterMove(
        -90.0, 500, TouchNavigationMath::panPosition(500, -90.0, 1000)) == -90.0);
    assert(TouchNavigationMath::inertiaVelocityAfterMove(
        90.0, 500, TouchNavigationMath::panPosition(500, 90.0, 1000)) == 90.0);
    assert(TouchNavigationMath::inertiaVelocityAfterMove(
        -90.0, 1000, TouchNavigationMath::panPosition(1000, -90.0, 1000)) == 0.0);

    // A swipe is measured in screen coordinates, so viewport motion does not
    // become new finger motion. The same finger displacement gives the same
    // result regardless of the current content zoom or view origin.
    assert(TouchNavigationMath::panPosition(250, 30.0, 2000) == 220);
    assert(TouchNavigationMath::panPosition(250, -30.0, 2000) == 280);
    assert(TouchNavigationMath::panPosition(5, 50.0, 2000) == 0);
    assert(TouchNavigationMath::panPosition(999, -50.0, 1000) == 1000);

    // Adversarial Android/iPhone touch coordinates: NaN/Inf should be ignored,
    // while extreme finite motion saturates at viewport bounds without
    // overflowing lround-to-int or wrapping to the opposite edge.
    const double panNan = std::numeric_limits<double>::quiet_NaN();
    const double panInf = std::numeric_limits<double>::infinity();
    assert(TouchNavigationMath::panPosition(250, panNan, 2000) == 250);
    assert(TouchNavigationMath::panPosition(250, panInf, 2000) == 250);
    assert(TouchNavigationMath::panPosition(250, -panInf, 2000) == 250);
    assert(TouchNavigationMath::panPosition(250, 1e300, 2000) == 0);
    assert(TouchNavigationMath::panPosition(250, -1e300, 2000) == 2000);
    assert(TouchNavigationMath::panPosition(250, 5.5, 2000) == 245);
    assert(TouchNavigationMath::panPosition(250, 0.0, -1) == 0);
    assert(TouchNavigationMath::panPosition(std::numeric_limits<int>::max(), -1e300,
        std::numeric_limits<int>::max()) == std::numeric_limits<int>::max());


    // The world coordinate under a pinch centroid remains screen-stationary:
    // anchor at content pixel 320, viewport pixel 120, doubling zoom moves
    // scroll offset to 520 (640 - 120).
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, 2.0, 4000, 200) == 520);
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, 0.5, 4000, 200) == 40);
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, 2.0, 400, 200) == 400);
    assert(TouchNavigationMath::zoomPosition(5.0, 120.0, 0.5, 400, 200) == 0);

    // A malformed pinch centroid/ratio must preserve the current scroll
    // position; extreme finite zoom math must saturate, never overflow int.
    const double zoomNan = std::numeric_limits<double>::quiet_NaN();
    const double zoomInf = std::numeric_limits<double>::infinity();
    assert(TouchNavigationMath::zoomPosition(zoomNan, 120.0, 2.0, 4000, 250) == 250);
    assert(TouchNavigationMath::zoomPosition(320.0, zoomInf, 2.0, 4000, 250) == 250);
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, zoomNan, 4000, 250) == 250);
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, zoomInf, 4000, 250) == 250);
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, 0.0, 4000, 250) == 250);
    assert(TouchNavigationMath::zoomPosition(1e300, 0.0, 1e300, 4000, 250) == 4000);
    assert(TouchNavigationMath::zoomPosition(-1e300, 0.0, 1e300, 4000, 250) == 0);
    assert(TouchNavigationMath::zoomPosition(1e308, 1e308, 1e308, 4000, 250) == 4000);
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, 2.0, -1, 250) == 0);
    assert(TouchNavigationMath::zoomPosition(zoomNan, 120.0, 2.0, 4000, -5) == 0);

    // Ctrl/Alt wheel zoom must preserve the viewport anchor at zoom limits,
    // ignore invalid OS samples, and clamp extreme finite wheel deltas.
    assert(TouchNavigationMath::wheelZoomTarget(100.0, 0.0, 10.0, 4000.0) == 100.0);
    assert(std::abs(TouchNavigationMath::wheelZoomTarget(100.0, 0.5, 10.0, 4000.0)
                    - 120.0) < 1e-8);
    assert(TouchNavigationMath::wheelZoomTarget(4000.0, 1.0, 10.0, 4000.0) == 4000.0);
    assert(TouchNavigationMath::wheelZoomTarget(10.0, -1.0, 10.0, 4000.0) == 10.0);
    assert(TouchNavigationMath::wheelZoomTarget(180.0, 1.0, 24.0, 180.0) == 180.0);
    assert(TouchNavigationMath::wheelZoomTarget(24.0, -1.0, 24.0, 180.0) == 24.0);
    assert(TouchNavigationMath::wheelZoomTarget(100.0, panNan, 10.0, 4000.0) == 100.0);
    assert(TouchNavigationMath::wheelZoomTarget(100.0, panInf, 10.0, 4000.0) == 100.0);
    assert(TouchNavigationMath::wheelZoomTarget(100.0, -panInf, 10.0, 4000.0) == 100.0);
    assert(TouchNavigationMath::wheelZoomTarget(100.0, 1e300, 10.0, 4000.0) == 4000.0);
    assert(TouchNavigationMath::wheelZoomTarget(100.0, -1e300, 10.0, 4000.0) == 10.0);

    // Ctrl/Alt wheel anchor must use the same bounded conversion as pinch.
    // Large finite coordinates must saturate without undefined int conversion;
    // malformed coordinates preserve the existing viewport offset.
    assert(TouchNavigationMath::zoomPosition(320.0, 120.0, 1.2, 4000, 200) == 264);
    assert(TouchNavigationMath::zoomPosition(100.0, 50.0, 1.5, 4000, 50) == 100);
    assert(TouchNavigationMath::zoomPosition(1e300, 40.0, 1.2, 4000, 250) == 4000);
    assert(TouchNavigationMath::zoomPosition(-1e300, 40.0, 1.2, 4000, 250) == 0);
    assert(TouchNavigationMath::zoomPosition(panNan, 40.0, 1.2, 4000, 250) == 250);
    assert(TouchNavigationMath::zoomPosition(320.0, panInf, 1.2, 4000, 250) == 250);

    // Slow pinch motion accumulates against the last APPLIED distance.
    // A 0.75px/frame motion should eventually trigger, not be discarded.
    const double applied = 100.0;
    assert(!TouchNavigationMath::pinchReady(applied, 100.75));
    assert(!TouchNavigationMath::pinchReady(applied, 101.50));
    assert(TouchNavigationMath::pinchReady(applied, 102.25));
    assert(TouchNavigationMath::pinchReady(applied, 97.9));
    assert(!TouchNavigationMath::pinchReady(0.0, 110.0));

    assert(std::abs(TouchNavigationMath::pinchRatio(100.0, 110.0) - 1.10) < 1e-8);
    assert(std::abs(TouchNavigationMath::pinchRatio(100.0, 200.0) - 1.18) < 1e-8);
    assert(std::abs(TouchNavigationMath::pinchRatio(100.0, 10.0) - 0.85) < 1e-8);
    assert(TouchNavigationMath::pinchRatio(0.0, 200.0) == 1.0);

    // Two fingers can briefly line up on an axis (separation <= 1px)
    // while rotating/crossing. Do not treat that singularity as a real
    // 15% zoom-out or move the last-applied pinch anchor to zero.
    assert(!TouchNavigationMath::pinchReady(100.0, 0.0));
    assert(!TouchNavigationMath::pinchReady(100.0, 1.0));
    assert(!TouchNavigationMath::pinchReady(100.0, -1.0));
    assert(TouchNavigationMath::pinchRatio(100.0, 0.0) == 1.0);
    assert(TouchNavigationMath::pinchRatio(100.0, 1.0) == 1.0);
    assert(TouchNavigationMath::pinchRatio(100.0, -1.0) == 1.0);
    assert(!TouchNavigationMath::pinchZoomChanges(100.0,
        TouchNavigationMath::pinchZoomTarget(100.0,
            TouchNavigationMath::pinchRatio(100.0, 0.0), 2.0, 4000.0)));
    // A valid new separation still zooms normally after the axis crossing.
    assert(TouchNavigationMath::pinchReady(100.0, 90.0));
    assert(TouchNavigationMath::pinchRatio(100.0, 90.0) == 0.90);
    // Direct malformed ratios must not jump to the minimum zoom either.
    assert(TouchNavigationMath::pinchZoomTarget(100.0, 0.0, 2.0, 4000.0) == 100.0);
    assert(TouchNavigationMath::pinchZoomTarget(100.0, -1.0, 2.0, 4000.0) == 100.0);

    // A malformed touch sample must not propagate NaN/Inf to JUCE zoom,
    // trigger a phantom pinch, or request a clip-renderer rebuild.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    assert(!TouchNavigationMath::pinchReady(100.0, nan));
    assert(!TouchNavigationMath::pinchReady(100.0, inf));
    assert(!TouchNavigationMath::pinchReady(inf, 120.0));
    assert(TouchNavigationMath::pinchRatio(100.0, nan) == 1.0);
    assert(TouchNavigationMath::pinchRatio(100.0, inf) == 1.0);
    assert(TouchNavigationMath::pinchRatio(inf, 120.0) == 1.0);
    assert(TouchNavigationMath::pinchZoomTarget(100.0, nan, 2.0, 4000.0) == 100.0);
    assert(TouchNavigationMath::pinchZoomTarget(100.0, inf, 2.0, 4000.0) == 100.0);
    assert(TouchNavigationMath::pinchZoomTarget(nan, 1.1, 2.0, 4000.0) == 2.0);
    assert(!TouchNavigationMath::pinchZoomChanges(100.0,
        TouchNavigationMath::pinchZoomTarget(100.0, nan, 2.0, 4000.0)));

    // Saturated phone pinch must not rebuild every clip renderer at the
    // horizontal/vertical zoom limits. A reversed pinch can zoom again.
    assert(TouchNavigationMath::pinchZoomTarget(4000.0, 1.18, 2.0, 4000.0) == 4000.0);
    assert(TouchNavigationMath::pinchZoomTarget(2.0, 0.85, 2.0, 4000.0) == 2.0);
    assert(TouchNavigationMath::pinchZoomTarget(180.0, 1.18, 24.0, 180.0) == 180.0);
    assert(TouchNavigationMath::pinchZoomTarget(24.0, 0.85, 24.0, 180.0) == 24.0);
    assert(!TouchNavigationMath::pinchZoomChanges(4000.0,
        TouchNavigationMath::pinchZoomTarget(4000.0, 1.18, 2.0, 4000.0)));
    assert(!TouchNavigationMath::pinchZoomChanges(180.0,
        TouchNavigationMath::pinchZoomTarget(180.0, 1.18, 24.0, 180.0)));
    assert(TouchNavigationMath::pinchZoomChanges(180.0,
        TouchNavigationMath::pinchZoomTarget(180.0, 0.85, 24.0, 180.0)));
    assert(TouchNavigationMath::pinchZoomChanges(4000.0,
        TouchNavigationMath::pinchZoomTarget(4000.0, 0.85, 2.0, 4000.0)));
    assert(std::abs(TouchNavigationMath::pinchZoomTarget(100.0, 1.1, 2.0, 4000.0)
                    - 110.0) < 1e-8);
    for (int i = 0; i < 1000; ++i)
        assert(!TouchNavigationMath::pinchZoomChanges(180.0,
            TouchNavigationMath::pinchZoomTarget(180.0, 1.18, 24.0, 180.0)));

    // Selected-region second tap => menu. A drag must cancel it, including
    // diagonal movements that stay below the per-axis threshold.
    assert(TouchNavigationMath::withinTapSlop(100, 100, 100, 100));
    assert(TouchNavigationMath::withinTapSlop(100, 100, 104, 104));
    assert(!TouchNavigationMath::withinTapSlop(100, 100, 106, 106));
    assert(!TouchNavigationMath::withinTapSlop(100, 100, 112, 100));
    assert(!TouchNavigationMath::withinTapSlop(100, 100, 100, 92));

    // Menu arms at 320ms, but never on a normal tap or a drag.
    assert(!TouchNavigationMath::contextHoldReady(100, 100, 100, 100, 100));
    assert(!TouchNavigationMath::contextHoldReady(319, 100, 100, 100, 100));
    assert(TouchNavigationMath::contextHoldReady(320, 100, 100, 104, 104));
    assert(!TouchNavigationMath::contextHoldReady(700, 100, 100, 108, 100));

    // Only a physical TOUCH finger gets second-tap context action. A mouse
    // first+second click must not open the radial/classic menu; an explicit
    // mouse right-click still does so in ArrangementViewCore::mouseUp.
    assert(TouchNavigationMath::selectedClipTapReady(true, 80, 100, 100, 100, 100));
    assert(!TouchNavigationMath::selectedClipTapReady(false, 80, 100, 100, 100, 100));
    assert(!TouchNavigationMath::selectedClipTapReady(true, 281, 100, 100, 100, 100));
    assert(!TouchNavigationMath::selectedClipTapReady(true, 80, 100, 100, 120, 100));
    assert(TouchNavigationMath::selectedSecondTapReady(true, true, 80, 100, 100, 100, 100));
    assert(TouchNavigationMath::selectedSecondTapReady(true, true, 280, 100, 100, 104, 104));
    assert(!TouchNavigationMath::selectedSecondTapReady(false, true, 80, 100, 100, 100, 100)); // mouse / pen
    assert(!TouchNavigationMath::selectedSecondTapReady(true, false, 80, 100, 100, 100, 100)); // first tap
    assert(!TouchNavigationMath::selectedSecondTapReady(true, true, 281, 100, 100, 100, 100)); // press too long
    assert(!TouchNavigationMath::selectedSecondTapReady(true, true, 120, 100, 100, 108, 100)); // drag
    assert(TouchNavigationMath::mouseDoubleClickMayOpenProperties(false, false)); // mouse L-button
    assert(!TouchNavigationMath::mouseDoubleClickMayOpenProperties(true, false)); // no touch property popup
    assert(!TouchNavigationMath::mouseDoubleClickMayOpenProperties(false, true)); // right click stays contextual
    std::cout << "TouchNavigationMath: touchscreen/mouse click routing assertions passed\n";
    return 0;
}
