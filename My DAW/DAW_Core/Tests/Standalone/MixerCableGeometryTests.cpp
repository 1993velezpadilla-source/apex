// Standalone: c++ -std=c++17 MixerCableGeometryTests.cpp -o cable-test
// With APEX_TEST_WITH_JUCE, also link BubblegumAnchorResolver.cpp,
// BubblegumCableMotionStabilityCore.cpp and the project's JUCE modules.
#include "../../Source/UICore/MixerCableGeometry.h"
#include <cmath>
#include <cstdio>

#ifdef APEX_TEST_WITH_JUCE
 #include "../../Source/Bubblegum/BubblegumAnchorResolver.h"
 #include "../../Source/Bubblegum/BubblegumCableSnapshotBuilder.h"
 #include "../../Source/Bubblegum/BubblegumCableMotionStabilityCore.h"
 #include "../../Source/BubblegumCable/BubblegumCableTypes.h"

struct Active
{
    bool exists(bubblegum::SendId) const { return true; }
    bool isActive(bubblegum::SendId) const { return true; }
};
#endif

int main()
{
    using Layout = DAW::MixerCableGeometry;
    for (int height = 38; height <= 104; ++height)
    {
        Layout::Point p {48.f,100.f};
        auto sockets = Layout::terminals(p,p.y+height+3.f);
        if (sockets.sc.y < p.y+24.f || sockets.wet.y < p.y+24.f
            || sockets.sc.y+11.f > p.y+height+3.f || sockets.wet.y+13.f > p.y+height+3.f
            || std::hypot(sockets.wet.x-sockets.sc.x,sockets.wet.y-sockets.sc.y)<29.f)
            return 12;
    }
    const auto at = [](Layout::Point p, float x, float y) {
        return std::abs(p.x - x) < 0.001f && std::abs(p.y - y) < 0.001f;
    };
    // Source and destination share one side only by stacking. Navigation
    // sits flush on the lower vertical edge, never in the gain control lane.
    for (int width = 1; width <= 4096; ++width)
        for (float margin : {0.f,8.f,28.f,30.5f,32.f,40.f,80.f})
            for (int side : {-1,1})
            {
                const float left = margin, right = left + width, host = right + margin;
                const auto tab = Layout::sideTab(left,right,220.f,host,side,false,true);
                const auto origin = Layout::sideTab(left,right,220.f,host,side,true,false);
                const auto stacked = Layout::sideTab(left,right,220.f,host,side,true,true);
                if (tab.x < 0.f || tab.x + tab.w > host || tab.h != 38.f
                    || tab.y + tab.h != 220.f || stacked.y + stacked.h > tab.y
                    || stacked.x != tab.x || !at(origin.centre(),tab.centre().x,tab.centre().y))
                    return 5;
                if (margin >= 28.f && ((side > 0 && tab.x != right)
                    || (side < 0 && tab.x + tab.w != left))) return 6;
            }
    for (int src : {-1,0,1})
        for (int dst : {-1,0,1})
            if (Layout::Bundle::outsideTogether(src,dst) != (src*dst == 1)) return 7;
    Layout::Bundle sends, chains;
    sends.slot(1) = 7;
    chains.slot(-1) = 3;
    if (sends.left != -1 || sends.right != 7 || chains.left != 3 || chains.right != -1) return 8;
    // Partial strip under the pinned Master: use the actual artwork centre,
    // even if just a fraction of a pixel is visible beyond its centre line.
    if (!at(Layout::endpoint({ 740.75f, 485.5f }, 30, 741, 520), 740.75f, 485.5f)
        || !at(Layout::endpoint({ 30, 485.5f }, 30, 741, 520), 30, 485.5f)
        || !at(Layout::endpoint({ 29.9f, 485.5f }, 30, 741, 520), 54, 520)
        || !at(Layout::endpoint({ 741, 485.5f }, 30, 741, 520), 717, 520)
        || !at(Layout::endpoint({ 741, 485.5f }, 30, 40, 520), 35, 520))
        return 1;

   #ifdef APEX_TEST_WITH_JUCE
    bubblegum::BubblegumAnchorResolver resolver;
    bubblegum::BubblegumCableSnapshotBuilder builder;
    bubblegum::BubblegumCableMotionStabilityCore motion;
    const bubblegum::BubblegumCableStyleSettingsCore::Style style;
    const std::vector<bubblegum::BubblegumSendRecord> routes {
        { "lead", "bus", 41 }, { "bus", "master", 42 }, { "bus", "lead", 43 }
    };
   #endif
    for (int frame = 0; frame < 600; ++frame)
    {
        const float scale = 0.75f + (frame % 6) * 0.25f;
        const float width = (float) (73 + frame % 100);
        const float height = (float) (145 + frame % 480);
        const float scroll = (frame % 37) * 0.75f;
        const float left = 12.375f + frame % 24;
        const float top = 3.125f + frame % 12;
        auto project = [&](float origin, float inset, bool pinned)
        {
            const auto tip = Layout::tip(width, height - inset);
            return Layout::endpoint({ left + scale * (origin + tip.x),
                                      top + scale * (inset + tip.y) },
                                    left, left + scale * (pinned ? 855 : 675), 9999.f);
        };
        const auto src = project(-scroll, 0, false);
        const auto dst = project(400 - scroll, 14, false);
        const auto bus = project(675, 0, true);
        const float y = top + scale * (height - height * 0.021f);
        if (!at(src, left + scale * (width / 2 - scroll), y)
            || !at(dst, left + scale * (400 + width / 2 - scroll), y + scale * 14 * 0.021f)
            || !at(bus, left + scale * (675 + width / 2), y))
            return 2;
       #ifdef APEX_TEST_WITH_JUCE
        resolver.clear();
        resolver.setTrackBounds("lead", { src.x, src.y, 0, 0 });
        resolver.setTrackBounds("bus", { dst.x, dst.y, 0, 0 });
        resolver.setTrackBounds("master", { bus.x, bus.y, 0, 0 });
        const auto snaps = builder.build(routes, Active{}, resolver);
        const auto live = motion.resolveStableSnapshots(snaps, 1.f / 60.f, style, true);
        if (live.size() != routes.size()) return 3;
        for (size_t i = 0; i < routes.size(); ++i)
        {
            const auto from = resolver.getBubblegumSendAnchor(routes[i].sourceTrackId);
            const auto to = resolver.getBubblegumReceiveAnchor(routes[i].destinationTrackId);
            DAW::BubblegumCableInput sc;
            sc.source = { from.x, from.y };
            sc.target = { to.x, to.y };
            if (!live[i].visible || live[i].endpoints.source != from || live[i].endpoints.destination != to
                || !at(i == 0 ? src : dst, sc.source.x, sc.source.y)
                || !at(i == 0 ? dst : i == 1 ? bus : src, sc.target.x, sc.target.y))
                return 4;
        }
       #endif
    }
    std::puts("Mixer cable geometry passed (600 frames).");
    return 0;
}
