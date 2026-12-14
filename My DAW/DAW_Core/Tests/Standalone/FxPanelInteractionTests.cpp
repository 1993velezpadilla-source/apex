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
    for (auto target : {Target::Body, Target::Bypass, Target::Remove, Target::Mix, Target::Handle})
    {
        g.begin(target);
        require(g.update(0, 20, 50) == Motion::Scroll);
        require(!g.canTap());
        require(g.update(0, 60, 800) == Motion::Scroll);
    }
    g.begin(Target::Handle);
    require(g.update(2, 2, 500) == Motion::Pending);
    require(g.update(0, 15, 520) == Motion::Reorder);
    g.begin(Target::Body);
    require(g.update(0, 20, 800) == Motion::Scroll);
    g.begin(Target::Mix);
    require(g.update(20, 2, 100) == Motion::Mix);
    require(g.update(20, 40, 200) == Motion::Mix);
    g.begin(Target::Remove);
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
