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
    std::cout << "FX_PANEL_INTERACTION_PASS checks=" << checks
              << " (screen fit, rotation, scroll lock, deliberate reorder, controls)\n";
}
