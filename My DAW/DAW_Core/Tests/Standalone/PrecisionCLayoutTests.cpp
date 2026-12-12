#include "../../Source/CompressorCore/PrecisionCLayout.h"
#include <cassert>
#include <cstdio>
using APEX::PrecisionC3::UI::Layout;
int main()
{
    int cases=0;
    for(int w:{320,360,390,540,700,740,820,960,1120,1600,2400})
    for(int h:{360,450,660,740,820,1180,1600})
    for(bool sc:{false,true}) for(bool details:{false,true})
    {
        const auto l=Layout::make(w,h,sc,details);
        const auto fits=[&](auto b){assert(b.w>0&&b.h>0&&b.x>=0&&b.y>=0&&b.x+b.w<=l.width&&b.bottom()<=l.height);};
        fits(l.scope);fits(l.plot);fits(l.meters);fits(l.voicing);fits(l.footer);
        fits(l.style);fits(l.character);fits(l.scToggle);fits(l.detailsToggle);fits(l.bypass);
        for(auto b:l.cards) {fits(b);assert(b.w>=130||!l.portrait);assert(b.h>=68);}
        for(auto b:l.settings) fits(b);
        assert(l.cards[0].y>=l.scope.bottom());
        assert(l.voicing.y>=l.cards[7].bottom());
        assert(l.plot.h>=152);
        if(sc) {fits(l.sidechain);fits(l.eq);fits(l.q);for(auto b:l.utility) if(b.w)fits(b);}
        if(details) {for(auto b:l.mini)fits(b);fits(l.routing);fits(l.automatic[2]);}
        const auto closed=Layout::make(w,h,false,details);
        assert(closed.scope.h>=l.scope.h);
        ++cases;
    }
    // Plenty of room in a normal desktop host: no letterboxing or scroll.
    auto desktop=Layout::make(1108,820,false);
    assert(!desktop.portrait&&desktop.height==820&&desktop.scope.h>300);
    auto phone=Layout::make(378,820,false);
    assert(phone.portrait&&phone.scope.h>=206&&phone.cards[0].h==68);
    std::printf("PRECISION_C_LAYOUT_PASS cases=%d (portrait, landscape, touch targets, expanded/collapsed, narrow PC)\n",cases);
}
