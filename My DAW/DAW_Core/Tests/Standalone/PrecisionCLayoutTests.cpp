#include "../../Source/CompressorCore/PrecisionCLayout.h"
#ifdef NDEBUG
#undef NDEBUG // This standalone regression must retain checks in Release.
#endif
#include <cassert>
#include <cstdio>
using APEX::PrecisionC3::UI::Layout;
int main()
{
    using Scale=APEX::PrecisionC3::UI::ScopeScale;
    static_assert(Scale::levelY(-120)==1 && Scale::levelY(6)==0);
    static_assert(Scale::reductionY(0)==0 && Scale::reductionY(60)==1);
    static_assert(Scale::boostY(0)==1 && Scale::boostY(-60)==0);
    static_assert(Scale::reductionY(12)==Scale::levelY(-12));
    static_assert(Scale::reductionY(12)<Scale::levelY(-24));
    static_assert(Scale::reductionY(12)>Scale::reductionY(6));
    static_assert(Scale::boostY(-36)<Scale::boostY(-24));
    static_assert(Scale::boostY(6)==1 && Scale::reductionY(-6)==0);
    for(int h=24;h<1024;++h)assert(h/Scale::ticks(h)>=16);
    int cases=0;
    // Usable client areas, after OS/host chrome; includes the Pixel front screen
    // in both orientations. A large scroll canvas is explicitly a failure.
    for(auto size:std::array<std::array<int,2>,12>{{{320,560},{350,600},{350,680},{390,740},
             {620,300},{700,320},{740,340},{820,400},{1080,700},{1120,820},{820,1180},{1920,1080}}})
    for(int state=0;state<3;++state)
    {
        const int w=size[0],h=size[1];const bool sc=state==1,details=state==2;
        const auto l=Layout::make(w,h,sc,details);
        assert(l.width==w&&l.height==h);
        const auto fits=[&](auto b){assert(b.w>0&&b.h>0&&b.x>=0&&b.y>=0&&b.x+b.w<=w&&b.bottom()<=h);};
        fits(l.voicing);fits(l.footer);fits(l.style);fits(l.character);
        fits(l.scToggle);fits(l.detailsToggle);fits(l.bypass);
        for(auto b:l.settings)fits(b);
        assert(l.knobDiameter<=56&&l.knobDiameter>=40);
        if(l.showPrimary)for(auto b:l.cards)fits(b);
        if(!sc&&!details)
        {
            fits(l.scope);fits(l.plot);fits(l.meters);assert(l.showPrimary);
            assert(l.plot.h>=28);
            assert(l.portrait?l.columns==2:l.columns==8);
        }
        if(sc){fits(l.sidechain);fits(l.eq);fits(l.trigger);fits(l.domain);fits(l.q);for(int i=0;i<3;++i)fits(l.utility[i]);}
        if(details){fits(l.secondary);for(auto b:l.mini)fits(b);fits(l.routing);fits(l.automatic[2]);}
        ++cases;
    }
    assert(Layout::make(740,340,false).cards[7].y==Layout::make(740,340,false).cards[0].y);
    const auto mobileLandscape=Layout::make(740,340,false);
    assert(mobileLandscape.plot.h>=140); // previously 68; keep the graph useful above knobs
    assert(mobileLandscape.scToggle.bottom()<=mobileLandscape.cards[0].y);
    assert(Layout::make(350,680,false).plot.h>=200);
    assert(Layout::make(1080,700,false).plot.h>=350);
    std::printf("PRECISION_C_LAYOUT_PASS cases=%d no_scroll=true knob_cap=56 (actual portrait/landscape host sizes and all panel states)\n",cases);
}
