#include "../../Source/UICore/FxPanelInteractionCore.h"
#include <cstdlib>
#include <iostream>

using namespace DAW::fxpanel;
int checks = 0;
void require(bool ok) { ++checks; if (!ok) std::exit(1); }
int main()
{
    for (auto area : { Bounds{8, 98, 377, 520}, Bounds{8, 98, 700, 180},
                       Bounds{0, 0, 200, 150}, Bounds{0, 0, 1920, 1080} })
        for (auto p : {Bounds{740, 200, 320, 370}, Bounds{-400, -100, 320, 370},
                       Bounds{1000, 1000, 34, 60}, Bounds{20, 120, 320, 370}})
        {
            auto b = fit(p, area);
            require(b.x >= area.x && b.y >= area.y);
            require(b.x + b.width <= area.x + area.width);
            require(b.y + b.height <= area.y + area.height);
            require(b.width <= p.width && b.height <= p.height);
        }
    TouchGesture g;
    for (int w : {180, 192, 204, 208, 220, 236, 264, 320, 600})
    {
        RowLayout r(w);
        require(r.hit(-1) == Target::None && r.hit(w) == Target::None);
        require(r.bypassEnd-r.bypassStart >= (w >= 204 ? 44 : 36));
        require(r.menuStart-r.mixEnd >= 4);
        require(r.mixStart-r.bypassEnd >= 38);
        for (int x=0; x<w; ++x)
        {
            const auto t = r.hit(x);
            if (x < r.bypassStart) require(t == Target::Handle);
            else if (x < r.bypassEnd) require(t == Target::Bypass);
            else if (x < r.mixStart) require(t == Target::Body);
            else if (x < r.mixEnd) require(t == Target::Mix);
            else if (x < r.menuStart || x >= r.menuEnd) require(t == Target::None);
            else require(t == Target::Menu);
            g.begin(t);
            for (int dx=-8; dx<=8; ++dx)
            {
                auto end = r.hit(x+dx);
                require(g.canTap(end,std::abs(dx)) == (t != Target::None && t == end && std::abs(dx)<8));
            }
            g.update(0,12,80);
            g.update(0,0,120);
            require(!g.canTap(t,0));
        }
    }
    for (auto target : {Target::Body, Target::Bypass, Target::Menu, Target::Mix, Target::Handle})
    {
        g.begin(target);
        const auto expected = target == Target::Mix ? Motion::Mix : Motion::Scroll;
        require(g.update(0, 20, 50) == expected);
        require(!g.canTap());
        require(g.update(0, 60, 800) == expected);
    }
    g.begin(Target::Handle);
    require(g.update(2, 2, 500) == Motion::Pending);
    require(g.update(0, 15, 520) == Motion::Reorder);
    g.begin(Target::Body);
    require(g.update(0, 20, 800) == Motion::Scroll);
    g.begin(Target::Mix);
    require(g.update(20, 2, 100) == Motion::Pending);
    require(g.update(20, 40, 200) == Motion::Mix);
    g.begin(Target::Menu);
    require(g.update(2, 2, 100) == Motion::Pending && g.canTap());
    // Vertical rails never create horizontal overflow, even when the rail
    // appears/disappears or DPI changes its thickness.
    for (int width : {0, 12, 100, 240, 320, 600})
        for (int rail : {12, 14, 18, 24})
        {
            const int content = listWidth(width, rail);
            require(content >= 0 && content <= width);
            require(content <= std::max(0, width - rail));
        }
    for (int view : {0, 1, 32, 46, 96, 138, 177, 204, 437})
        for (int rows : {0, 1, 3, 4, 8, 32, 128})
        {
            const EyeRail rail(view, rows * 56 + 8);
            if (!rail.scrollable())
            {
                require(rail.thumb(0) == view * 0.5f);
                require(rail.scrollFor(200.f) == 0);
                continue;
            }
            require(rail.scrollFor(-10.f) == 0 && rail.scrollFor(float(view + 10)) == rail.limit);
            require(rail.thumb(0) == rail.inset && rail.thumb(rail.limit) == view - rail.inset);
            for (int y = 0; y <= rail.limit; ++y)
            {
                require(rail.scrollFor(rail.thumb(y)) == y);
                require(rail.thumb(y - 1) <= rail.thumb(y));
            }
        }
    require(edgeScrollStep(80, 160) == 0);
    require(edgeScrollStep(0, 160) < 0);
    require(edgeScrollStep(159, 160) > 0);
    require(edgeScrollStep(0, 0) == 0);
    require(edgeScrollStep(-50, 160) == -8);
    require(edgeScrollStep(220, 160) == 8);
    int scroll = 0;
    const int viewportTop = 90, height = 160, count = 20;
    const int maximum = 4 + count * 36 - height;
    for (int tick = 0; tick < 120; ++tick)
    {
        scroll = std::clamp(scroll + edgeScrollStep(height - 1, height), 0, maximum);
        require(scroll >= 0 && scroll <= maximum);
    }
    require(scroll == maximum);
    const int bottom = insertionIndex(viewportTop + height, viewportTop, scroll, count);
    require(bottom == count);
    require(moveDestination(0, bottom, count) == count - 1);
    // Keep the pointer still at the top and continue scrolling on timer ticks.
    for (int tick = 0; tick < 120; ++tick)
    {
        scroll = std::clamp(scroll + edgeScrollStep(0, height), 0, maximum);
        require(scroll >= 0 && scroll <= maximum);
    }
    require(scroll == 0);
    const int top = insertionIndex(viewportTop, viewportTop, scroll, count);
    require(top == 0);
    require(moveDestination(count - 1, top, count) == 0);
    require(insertionIndex(viewportTop + 4, viewportTop, 3 * 36, count) == 3);
    require(moveDestination(0, 3, count) == 2);
    require(moveDestination(3, 3, count) == 3);
    std::cout << "FX_PANEL_INTERACTION_PASS checks=" << checks
              << " (screen fit, vertical-only scrolling, held-edge autoscroll, exact drop, touch/mouse gestures)\n";
}
