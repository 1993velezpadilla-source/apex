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
    const auto at = [](Layout::Point p, float x, float y) {
        return std::abs(p.x - x) < 0.001f && std::abs(p.y - y) < 0.001f;
    };
    if (!at(Layout::offscreenAnchor(100, 500, 464, -1, false), 122, 464)
        || !at(Layout::offscreenAnchor(100, 500, 464, -1, true), 170, 464)
        || !at(Layout::offscreenAnchor(100, 500, 464, 1, false), 478, 464)
        || !at(Layout::offscreenAnchor(100, 500, 464, 1, true), 430, 464))
        return 5;
    for (int width = 1; width <= 4096; ++width)
    {
        const float left = 30.5f, right = left + width;
        const auto l = Layout::offscreenAnchor(left, right, 55.f, -1, false);
        const auto ls = Layout::offscreenAnchor(left, right, 55.f, -1, true);
        const auto r = Layout::offscreenAnchor(left, right, 55.f, 1, false);
        const auto rs = Layout::offscreenAnchor(left, right, 55.f, 1, true);
        const auto pad = std::min(22.f, width / 8.f);
        if (l.x - pad < left || r.x + pad > right || l.x + 2 * pad > ls.x
            || ls.x + 2 * pad > rs.x || rs.x + 2 * pad > r.x)
            return 6;
    }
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
