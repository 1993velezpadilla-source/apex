#include "../../../../Apple/ApexPencilContact.h"
#include "../../Source/UICore/ArrangementHeaderLayout.h"
#include "../../Source/UICore/MobileWorkspace.h"
#include "../../Source/UICore/BubblegumMatrixLayout.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

using namespace DAW::mobile;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "Workspace failed at %d: %s\n",__LINE__,#c); std::abort(); } } while (false)
static bool inside(PanelBounds b,int w,int h)
{
    return b.x>=0 && b.y>=0 && b.width>=0 && b.height>=0 && b.x+b.width<=w && b.y+b.height<=h;
}

static void checkIosDevicePanel(int w, int h)
{
    const auto p=iosDevicePanel(w,h);
    const auto next=iosDevicePanel(p.width,p.height);
    CHECK(p.width==next.width && p.height==next.height);
    CHECK(p.width<=w && p.height<=h);
    const PanelBounds items[]{p.title,p.meter,p.close,p.backend,p.output,p.input,p.rate,p.buffer,p.status,p.apply};
    int previous=0;
    for(auto b:items)
    {
        CHECK(inside(b,p.width,p.height));
        for (int i=0;i<previous;++i)
        {
            const auto a=items[i];
            CHECK(a.x+a.width<=b.x || b.x+b.width<=a.x || a.y+a.height<=b.y || b.y+b.height<=a.y);
        }
        ++previous;
    }
    for(auto b:{p.backend,p.output,p.input,p.rate,p.buffer})
        CHECK(b.width>=192 && b.height>=44);
    for(auto b:{p.close,p.apply})
        CHECK(b.width>=44 && b.height>=44);
}

static void checkToolbar(int viewport, bool mobile, bool piano)
{
    const int h = mobile ? 44 : 48;
    const auto header = arrangementHeader(viewport, h, mobile, piano);
    const int w = header.stripWidth;
    const auto strip = arrangementStrip(w, h, mobile);
    PanelBounds slots[24]{};
    int count = 0;
    const auto add = [&](PanelBounds item, int width)
    {
        CHECK(inside(item,width,h));
        if (item.width == 0) return;
        CHECK(item.height > 0);
        for (int i=0; i<count; ++i)
            CHECK(item.x + item.width <= slots[i].x || slots[i].x + slots[i].width <= item.x);
        slots[count++] = item;
    };
    CHECK(w >= 0 && w <= viewport);
    if (mobile) CHECK(strip.add.width == 0);
    if (!mobile && viewport>=880) CHECK(strip.add.width==44 && strip.add.height==40);
    int direct = 0;
    for (auto tool:strip.tools)
    {
        add(tool,w);
        if (tool.width) { CHECK(tool.width>=36); ++direct; }
    }
    if (w >= 36 && direct < 10) CHECK(strip.more.width >= 36);
    if (!mobile && w>=36 && !strip.metro.width) CHECK(strip.more.width>=36);
    if (mobile && w >= 382) CHECK(direct==10);
    for (auto item:{strip.more, strip.add, strip.playlist, strip.arm, strip.snap, strip.metro})
        add(item,w);
    for (auto item:{header.eye, header.lock, header.history, header.piano})
        add(item,viewport);
    if (header.shield.width)
    {
        CHECK(header.shield.x >= w);
        CHECK(header.eye.x == header.shield.x);
        CHECK(header.lock.x + header.lock.width == header.shield.x + header.shield.width);
        if (header.history.width) CHECK(header.shield.x + header.shield.width <= header.history.x);
    }
}

static void checkToolbarWidths()
{
    int cases = 0;
    for(int w=0; w<=4096; ++w)
        for(bool mobile:{false,true})
            for(bool piano:{false,true})
            {
                checkToolbar(w,mobile,piano);
                ++cases;
            }
    for(int w : {440,568,640,667,747,768,852,932,1024,1194,1366})
    {
        int before=0;
        for (int step=0; step<3; ++step)
        {
            const int viewport=w-phoneTrackListWidth(240,w,step==1);
            const auto layout=arrangementHeader(viewport,44,true,false);
            CHECK(layout.stripWidth==viewport-168);
            if (step==0) before=layout.stripWidth;
            if (step==1) CHECK(layout.stripWidth>before);
            if (step==2) CHECK(layout.stripWidth==before);
        }
    }
    CHECK(arrangementHeader(460,0,false,false).stripWidth==0);
    std::printf("PASS: %d pinned toolbar layouts and 11 Tracks fold/reopen sequences.\n", cases);
}

static void checkWindowEdges()
{
    int cases=0;
    const auto test=[&](int w,int h,int left,int top,int right,int bottom)
    {
        const PanelBounds inner{left,top,w-left-right,h-top-bottom};
        const auto e=windowEdges(w,h,inner);
        const PanelBounds parts[]{inner,e.top,e.bottom,e.left,e.right};
        int total=0;
        for(int i=0;i<5;++i)
        {
            const auto a=parts[i];
            CHECK(inside(a,w,h));
            total+=a.width*a.height;
            for(int j=0;j<i;++j)
            {
                const auto b=parts[j];
                CHECK(a.x+a.width<=b.x || b.x+b.width<=a.x || a.y+a.height<=b.y || b.y+b.height<=a.y);
            }
        }
        CHECK(total==w*h);
        CHECK(e.left.width==left && e.right.width==right);
        CHECK(e.top.height==top && e.bottom.height==bottom);
        ++cases;
    };
    test(2556,1178,177,0,177,63);
    test(2868,1320,186,0,186,63);
    test(1536,792,82,0,0,0);
    test(1792,1280,96,0,0,0);
    test(2388,1668,0,64,0,50);
    test(1334,750,0,0,0,0);
    for(int w=321;w<=1800;++w)
        for(int left:{0,1,42,62,87})
            for(int right:{0,1,42,62,87})
                for(int top:{0,32})
                    for(int bottom:{0,21})
                        test(w,320,left,top,right,bottom);
    const auto empty=[](WindowEdges e)
    {
        for (auto b:{e.top,e.bottom,e.left,e.right}) CHECK(b.width*b.height==0);
    };
    test(390,844,0,59,0,34);
    test(810,1080,0,24,0,21);
    test(822,822,14,6,4,20);
    for (int w : {270,320,393,411,480,536,688,768,834,1024,1194,1366})
        for (int h : {260,320,384,412,540,781,852,1120,1366})
            for (int left : {0,12,42,64})
                for (int top : {0,20,59})
                    for (int right : {0,47,64})
                        for (int bottom : {0,21,34,50})
                        {
                            const auto frame = mobileContentFrame(w,h,left,top,right,bottom);
                            CHECK(inside(frame,w,h));
                            CHECK(frame.y==top && frame.y+frame.height==h);
                            CHECK(frame.x==(w>h ? 0 : left));
                            CHECK(frame.x + frame.width == w-right);
                            const int internalLeft = left-frame.x;
                            CHECK(frame.width-internalLeft == w-left-right);
                            CHECK(frame.height-bottom == h-top-bottom);
                            test(w,h,frame.x,frame.y,right,0);
                        }
    CHECK(mobileContentFrame(0,0,0,0,0,0).width == 0);
    CHECK(mobileContentFrame(320,590,220,0,101,0).width == 320);
    CHECK(mobileContentFrame(320,590,0,560,0,30).height == 590);
    empty(windowEdges(844,390,{0,40,390,750}));
    empty(windowEdges(844,390,{}));
    empty(windowEdges(0,0,{}));
    std::printf("PASS: %d mobile edge partitions without overlap or gaps.\n",cases);
}

// A stale hover at the press point must not be passed to the current
// component as the last drag. Exercise the same policy the iOS peer uses.
static void checkPencilRelease()
{
    struct XY { float x, y; };
    using Contact = apex_input::PencilContact<unsigned, XY>;
    Contact contact;
    CHECK(Contact::allowHover(false, false));
    CHECK(!Contact::allowHover(true, false));
    CHECK(!Contact::allowHover(false, true));
    CHECK(!Contact::allowHover(true, true));
    const XY down {25.5f, 54.25f};
    for (unsigned id = 1; id <= 512; ++id)
    {
        XY up = down;
        CHECK(!contact.move(id, down));
        CHECK(contact.begin(id, down));
        CHECK(!contact.begin(id + 1, down));
        for (int i = 1; i <= 120; ++i)
            CHECK(contact.move(id, {down.x + i*5.f, down.y + i*.25f}));
        CHECK(!contact.move(id + 1, down));
        CHECK(!contact.finish(id + 1, up));
        CHECK(contact.finish(id, up));
        CHECK(up.x == 625.5f && up.y == 84.25f);
        CHECK(!contact.finish(id, up));
        CHECK(contact.begin(id, down));
        CHECK(contact.finish(id, up));
        CHECK(up.x == down.x && up.y == down.y);
    }
    std::puts("PASS: 512 Pencil drags and taps with stale release, hover and foreign contacts.");
}

static void checkTabletMatrix()
{
    namespace Matrix = DAW::BubblegumMatrix;
    CHECK(Matrix::mobileEnabled(true, false));
    CHECK(Matrix::mobileEnabled(true, true));
    CHECK(!Matrix::mobileEnabled(false, false));
    CHECK(Matrix::mobileEnabled(false, true));
    int cases = 0;
    for (int width : {320, 375, 507, 600, 744, 768, 820, 834, 1024, 1194, 1366})
        for (int height : {320, 430, 600, 768, 834, 1024, 1366})
        {
            const auto compact = fitBubblegumSends(width, height, width, height, true, 52, 96);
            const auto button = Matrix::button(compact.width, true, false, true);
            const auto close = phoneCloseTouchBounds(compact.width, compact.height);
            CHECK(button.w >= 44 && button.h >= 44 && button.x > 49);
            CHECK(button.x + button.w <= close.x - 44 && button.y + button.h <= 52);
            CHECK(Matrix::button(compact.width, false, false, true).w == 0);
            const int usableW = width - 2*14 - 20 - 10;
            const int usableH = height - 52 - 96 - 2*14 - 68;
            for (int tracks : {1, 2, 8, 16, 32, 64})
            {
                const auto grid = Matrix::layout(usableW, usableH, tracks, tracks);
                CHECK(grid.columns >= 1 && grid.columns <= tracks && grid.rows >= 1);
                CHECK(grid.left >= 0 && grid.left + grid.columns * grid.width
                      + (grid.columns - 1) * grid.gap <= usableW);
                CHECK(grid.height == Matrix::heading + grid.rows * Matrix::rowHeight + Matrix::footer);
                if (width < 600) CHECK(grid.columns == 1);
                if (width == 1366 && tracks >= 8) CHECK(grid.columns >= 4);
                ++cases;
            }
        }
    std::printf("PASS: %d tablet Matrix grids, mobile opt-in and header hit targets.\n",cases);
}

int main()
{
    checkTabletMatrix();
    checkPencilRelease();
    checkWindowEdges();
    checkToolbarWidths();
    int panels=0;
    for(int w=264;w<=1400;++w)
        for(int h:{276,280,288,304,331,350,371,372,373,393,450,568,768,820,1024,1366})
            if(h>=372 || w>=420)
            {
                checkIosDevicePanel(w,h);
                ++panels;
            }
    // Simulate an uninterrupted recording. The audio thread does not
    // broadcast positionChanged; UI ticks should extend the runway rarely.
    double extent=timelinePhonePlaybackExtentSeconds(0,0);
    int extensions=0;
    for(int tick=0;tick<3600*60;++tick)
    {
        const double now=tick/60.0;
        if(now+kTimelinePhoneGrowthWarningSeconds>extent)
        {
            extent=timelinePhonePlaybackExtentSeconds(0,now);
            ++extensions;
        }
        CHECK(extent>=now+kTimelinePhoneGrowthWarningSeconds);
    }
    CHECK(extensions==7);
    std::printf("PASS: %d iOS panel layouts, %d timeline extensions over one simulated hour.\n",panels,extensions);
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
