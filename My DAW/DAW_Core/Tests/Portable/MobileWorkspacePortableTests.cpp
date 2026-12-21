#include "../../Source/UICore/MobileWorkspace.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

using namespace DAW::mobile;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "Workspace failed at %d: %s\n",__LINE__,#c); std::abort(); } } while (false)
static bool inside(PanelBounds b,int w,int h)
{
    return b.x>=0 && b.y>=0 && b.width>=0 && b.height>=0 && b.x+b.width<=w && b.y+b.height<=h;
}

int main()
{
    int cases=0;
    for (int w=0; w<=1600; ++w)
        for (int h : {0,1,43,44,115,179,200,203,204,205,218,240,247,248,249,
                      253,254,260,290,316,318,320,360,391,440,480,545,600,700,768,852,910,1024,1400})
            for (bool full : {false,true})
            {
                const auto s=workspace(w,h,full);
                CHECK(inside(settingsWindow(w,h),w,h));
                CHECK(s.top+s.transport<=h && s.transport>=0 && s.top>=0);
                CHECK(!s.immersive || (full && s.wideDeck && !s.portrait && s.top==0));
                CHECK(!s.portrait || !s.wideDeck);
                CHECK(inside(s.readouts,w,h));
                if (!s.immersive) CHECK(s.readouts.y+s.readouts.height<=s.top);
                if (s.wideDeck || s.compactDeck)
                {
                    const auto d=s.wideDeck ? landscapePhoneDeck(w,s.transport,s.immersive) : premiumPhoneDeck(w,s.transport);
                    for (auto r : {d.play,d.stop,d.record,d.mixer,d.sends,d.fx})
                        CHECK(r.width>=44 && r.height>=44 && r.x>=0 && r.x+r.width<=w && r.y>=0 && r.y+r.height<=s.transport);
                    CHECK(h-s.top-s.transport>=72);
                }
                if (w>h && h>=204 && !s.immersive)
                {
                    const auto f=workspaceMixer(w,h,s.top,s.transport,60,true);
                    CHECK(floatingMixerFits(f,f.window));
                    CHECK(f.window.y>=s.top && f.window.y+f.window.height<=h-s.transport);
                    const auto plain=workspaceMixer(w,h,s.top,s.transport,60,false);
                    const int reserve=exteriorHeight(plain.safe.height,60);
                    CHECK(f.safe.height+reserve==plain.safe.height);
                    CHECK(f.window.y+f.window.height+reserve<=h-s.transport);
                    if (plain.safe.height>=186) CHECK(reserve>=38 && f.window.height>=148);
                    if (reserve>0)
                    {
                        CHECK(f.window.height-60>=88);
                        if (w >= 264) CHECK(f.safe.x >= 32 && f.safe.x+f.safe.width <= w-32);
                    }
                }
                ++cases;
            }
    CHECK(workspace(420,390,false).compactDeck);
    CHECK(!workspace(420,390,false).portrait);
    CHECK(workspace(390,420,false).portrait);
    CHECK(workspace(700,700,false).portrait);
    CHECK(workspace(440,204,false).top==88);
    CHECK(workspace(640,320,false).top==44);
    CHECK(workspace(639,320,false).top==88);
    CHECK(workspace(820,1180,true).portrait);
    CHECK(workspace(1180,820,true).immersive);
    CHECK(workspace(1024,768,false).wideDeck);
    const auto large=workspaceMixer(1140,780,44,48,60,true);
    const auto cover=workspaceMixer(690,320,44,48,60,true);
    const auto narrow=workspaceMixer(470,316,88,48,60,true);
    CHECK(cover.window.height>=148 && cover.safe.height+38<=216);
    MixerPlacement state;
    auto b=state.reset(large);
    for(int n=0;n<100;++n)
        for (auto f : {cover,narrow,large})
        {
            b=state.resolve(f,b);
            CHECK(MixerPlacement::equal(b,f.window));
            CHECK(!state.manual && floatingMixerFits(f,b));
        }
    const PanelBounds user{225,115,670,500};
    b=state.resolve(large,user);
    CHECK(state.manual && MixerPlacement::equal(b,user));
    for(int n=0;n<100;++n)
        for(auto f:{narrow,cover,large})
        {
            b=state.resolve(f,b);
            CHECK(state.manual && floatingMixerFits(f,b));
            CHECK(MixerPlacement::equal(state.preferred,user));
        }
    CHECK(MixerPlacement::equal(b,user));
    state.reset(cover);
    const PanelBounds shortMix{60,55,445,180};
    auto off=workspaceMixer(690,320,44,48,60,false);
    b=state.resolve(off,shortMix);
    b=state.resolve(cover,b);
    CHECK(floatingMixerFits(cover,b) && b.height+38<=216);
    b=state.resolve(off,b);
    CHECK(MixerPlacement::equal(b,shortMix));
    std::printf("PASS: %d viewport states, 600 consecutive resizes, manual placement, routing toggle.\n",cases);
}
