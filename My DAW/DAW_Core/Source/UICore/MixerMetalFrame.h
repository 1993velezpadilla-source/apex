#pragma once

#include <juce_graphics/juce_graphics.h>
#include "MixerCableGeometry.h"
#include "ChampagneSelection.h"
#include "GraphicsQuality.h"

namespace DAW::hardware
{
// Shared by the arranger bezel and its moving selection outline.
inline float headerBevelUnit(float w, float h) noexcept
{
    return juce::jmin(.46f*w, .83f*h, 68.f);
}

// Layout and paint share the inner shoulder and rail dimensions. Keep
// the control faces beyond the widest part of all four illuminated cuts.
inline constexpr float rowShoulder = .222f;
inline constexpr float rowRail = .029f;

inline juce::Point<float> headerInsets(float w, float h) noexcept
{
    const float u = headerBevelUnit(w,h);
    const float side = juce::jmax(12.f, std::ceil(rowShoulder*u + 3.f));
    const float rail = std::ceil(juce::jmin(.92f,.05f*u) + rowRail*u + .5f);
    return {juce::jmin(side, w*.20f), juce::jmin(rail, h*.12f)};
}

#if defined(APEX_LITE) && APEX_LITE
inline constexpr bool liteHardware = true;
#else
inline constexpr bool liteHardware = false;
#endif

// Android Low keeps the control geometry and live indicators but skips
// the machined finishes, including when Auto resolves to Low.
inline bool flatAndroidFinish() noexcept
{
    if constexpr (liteHardware) return true;
   #if JUCE_ANDROID
    return graphics::quality() == graphics::Quality::Low;
   #else
    return false;
   #endif
}

namespace bezel
{
using Point = juce::Point<float>;
using Ink = juce::Colour;
using Ramp = juce::ColourGradient;

// Lite uses the same strip bounds and cable anchor in both orientations.
// Draw only the interior and a narrow border so the channel colour survives
// selection without making the whole track a translucent overlay.
inline void liteStrip(juce::Graphics& g, float w, float h, Ink track, bool selected, bool row)
{
    auto bounds = juce::Rectangle<int>(juce::roundToInt(w), juce::roundToInt(h));
    g.setColour(Ink(selected ? 0xffff4788 : 0xff424755));
    g.drawRect(bounds, 1);
    bounds.reduce(1, 1);
    g.setColour(track);
    g.fillRect(row ? bounds.removeFromLeft(3) : bounds.removeFromTop(3));
    g.setColour(Ink(selected ? 0xff252833 : 0xff15171e));
    g.fillRect(bounds);
}

inline juce::Path facet(std::initializer_list<Point> corners, bool closed = true)
{
    juce::Path p;
    p.preallocateSpace(static_cast<int>(corners.size()) * 3 + 1);
    p.startNewSubPath(*corners.begin());
    for (auto i = corners.begin() + 1; i != corners.end(); ++i)
        p.lineTo(*i);
    if (closed) p.closeSubPath();
    return p;
}

inline void edge(juce::Graphics& g, const juce::Path& path, Ink ink, float width)
{
    g.setColour(ink);
    g.strokePath(path, juce::PathStrokeType(width, juce::PathStrokeType::curved,
                                          juce::PathStrokeType::rounded));
}

// A small light source behind the bevel, plus a narrow bright core. Both
// follow the same machined edge and are stable at fractional display scales.
inline void seam(juce::Graphics& g, const juce::Path& path, Point hot, Ink hue, float width)
{
    if (graphics::quality() != graphics::Quality::Low)
    {
        const float r = width * 14.f;
        Ramp bloom(hue.withAlpha(.46f), hot, hue.withAlpha(0.f), hot.translated(r, 0.f), true);
        bloom.addColour(.36, hue.withAlpha(.15f));
        bloom.addColour(.68, hue.withAlpha(.045f));
        g.setGradientFill(bloom);
        g.fillRect(hot.x - r, hot.y - r, 2.f * r, 2.f * r);
        edge(g, path, hue.withAlpha(.09f), 7.f * width);
        edge(g, path, hue.withAlpha(.16f), 4.f * width);
        edge(g, path, hue.withAlpha(.35f), 2.25f * width);
    }
    edge(g, path, hue, width);
    edge(g, path, hue.interpolatedWith(juce::Colours::white, .62f), width * .39f);
}

inline void enamel(juce::Graphics& g, const juce::Path& face, float w, float h, float line, bool selected)
{
    // The selected strip has a cool graphite finish, baked directly into
    // the existing gradient so the animated highlight needs no panel fill.
    Ramp black(Ink(selected ? 0xff101d2e : 0xff0c0c10), 0.f, 0.f,
               Ink(selected ? 0xff23152e : 0xff0b0b0d), w, h * .4f, false);
    black.addColour(.22, Ink(selected ? 0xff152939 : 0xff141417));
    black.addColour(.49, Ink(selected ? 0xff10171f : 0xff101012));
    black.addColour(.85, Ink(selected ? 0xff242038 : 0xff151517));
    g.setGradientFill(black);
    g.fillPath(face);
    if (graphics::quality() != graphics::Quality::Low)
        edge(g, face, Ink(0xb5000000), line * 2.7f);
    edge(g, face, Ink(0x608c8b96), line * .66f);
}

inline void perimeter(juce::Graphics& g, const juce::Path& path, bool selected, float line, Ink track)
{
    if (selected)
        champagne::contour(g, path, line, track);
    else
        edge(g, path, Ink(0x668c8c99), line * .62f);
}

// Share the original octagon with the selection overlay. The short
// diagonals retain the channel colour even when the strip is selected.
inline void flatFrame(juce::Graphics& g, const champagne::Rim& rim,
                      const juce::Path& outer, Ink track, bool selected)
{
    g.setColour(Ink(selected ? 0xff182939 : 0xff15151a));
    g.fillPath(outer);
    perimeter(g, outer, selected, rim.line, track);
    g.setColour(track);
    for (int i = 1; i < 8; i += 2)
        g.drawLine({rim.corners[i], rim.corners[(i + 1) % 8]}, 1.4f * rim.line);
}

// Build the cached face and the moving overlay from identical vertices.
inline champagne::Rim rowRim(float w, float h, bool header = false)
{
    const float u = header ? headerBevelUnit(w,h) : juce::jmin(w * .265f, h, 180.f);
    const float a = header ? juce::jmin(.92f,.05f*u) : .012f*u;
    const float cut = .180f*u, corner = .208f*u;
    return {{{{cut,a},{w-cut,a},{w-a,corner},{w-a,h-corner},
               {w-cut,h-a},{cut,h-a},{a,h-corner},{a,corner}}},
            juce::jlimit(.86f, 2.1f, .0092f*u)};
}

// Match the metal at the foot of the strip. Only the coloured seams and
// the eye retain their bright highlights.
inline Ramp charcoal(Point start, Point end)
{
    Ramp metal(Ink(0xff272629), start, Ink(0xff141316), end, false);
    metal.addColour(.35, Ink(0xff59575b));
    metal.addColour(.45, Ink(0xff353438));
    return metal;
}

inline void row(juce::Graphics& g, float w, float h, Ink track, bool selected, bool header = false)
{
    if constexpr (liteHardware)
    {
        liteStrip(g, w, h, track, selected, true);
        return;
    }
    const auto rim = rowRim(w,h,header);
    const float u = header ? headerBevelUnit(w,h) : juce::jmin(w * .265f, h, 180.f);
    const float a = rim.corners[0].y, cut = rim.corners[0].x, corner = rim.corners[2].y;
    const float line = rim.line;
    const auto outer = rim.path();
    if (flatAndroidFinish())
    {
        flatFrame(g, rim, outer, track, selected);
        return;
    }
    Ramp steel(Ink(0xff1a191e), 0.f, 0.f, Ink(0xff242327), w, 0.f, false);
    steel.addColour(.06, Ink(0xff78767c));
    steel.addColour(.16, Ink(0xff2e2d31));
    steel.addColour(.37, Ink(0xff58565a));
    steel.addColour(.48, Ink(0xffa09d9f));
    steel.addColour(.56, Ink(0xff434145));
    steel.addColour(.79, Ink(0xff252428));
    steel.addColour(.94, Ink(0xff69676c));
    g.setGradientFill(header ? steel : charcoal({0.f,0.f}, {w,0.f}));
    g.fillPath(outer);

    const float x = .061f*u, y = a + rowRail*u, shoulder = rowShoulder*u;
    const float bend = .134f*u, top = .238f*u, end = .347f*u;
    for (bool bottom : {false, true})
    {
        const float ridge = bottom ? h - y : a;
        g.setGradientFill(Ramp::vertical(Ink(header ? 0x44ffffff : 0x10ffffff), ridge, Ink(0x99000000), ridge + y - a));
        g.fillRect(cut, ridge, w - 2*cut, y - a);
        for (bool right : {false, true})
        {
            auto p = [=](float px, float py) { return Point(right ? w-px : px, bottom ? h-py : py); };
            const auto wing = facet({p(cut,a), p(a,corner), p(x,end), p(bend,top), p(shoulder,y)});
            Ramp bevel(Ink(0xff2d2b31), p(cut,a), Ink(0xff39383e), p(x,end), false);
            bevel.addColour(.36, Ink(0xff78767b));
            bevel.addColour(.62, Ink(bottom ? 0xff8b888e : 0xffd6d3d6));
            bevel.addColour(.76, Ink(0xff646267));
            g.setGradientFill(header ? bevel : charcoal(p(cut,a),p(x,end)));
            g.fillPath(wing);
            g.setColour(Ink(0x990d0b11));
            g.fillPath(facet({p(x,end), p(bend,top), p(shoulder,y), p(.11f*u,.226f*u)}));
            g.setColour(Ink(header ? 0x99fafaff : 0x6bbdb9c0));
            g.drawLine({p(a,corner), p(x,end)}, line * .52f);
            g.drawLine({p(cut,a), p(shoulder,y)}, line * .56f);
        }
    }

    const auto face = facet({{shoulder,y},{w-shoulder,y},{w-bend,top},{w-x,end},
                             {w-x,h-end},{w-bend,h-top},{w-shoulder,h-y},{shoulder,h-y},
                             {bend,h-top},{x,h-end},{x,end},{bend,top}});
    enamel(g, face, w, h, line, selected);
    for (bool bottom : {false, true})
        for (bool right : {false, true})
        {
            auto p = [=](float px, float py) { return Point(right ? w-px : px, bottom ? h-py : py); };
            const auto elbow = p(bend,top);
            seam(g, facet({p(shoulder,y), elbow, p(x,end)}, false), elbow, track, line);
        }
    perimeter(g, outer, selected, line, track);
}

struct ColumnFrame
{
    champagne::Rim rim;
    float shoulder, crown, lift, ankle;
};

inline ColumnFrame columnFrame(float w, float h, float head, float foot)
{
    const auto tip = MixerCableGeometry::tip(w, h);
    const float line = juce::jlimit(.86f, 2.4f, juce::jmin(w * .009f, h * .008f));
    const float a = juce::jmin(.014f * w, line * 1.25f, h * .008f);
    const float shoulder = head > 3.f ? juce::jmin(.31f*w, .73f*head) : 0.f;
    const float crown = juce::jmax(head, 3.f*a);
    // On tall windows the triangular connector follows the very same
    // projected point as the two cable types. Lengthen the flat rails first.
    const float lift = juce::jmin(.39f*w, juce::jmax(0.f, foot - (h - tip.y)));
    const float base = tip.y - lift, ankle = juce::jmin(.17f*w, .56f*lift);
    const champagne::Rim rim{{{{a+shoulder,a},{w-a-shoulder,a},
                                 {w-a,.73f*crown},{w-a,base+.12f*lift},
                                 {w-a-ankle,h-a},{a+ankle,h-a},
                                 {a,base+.12f*lift},{a,.73f*crown}}}, line};
    return {rim, shoulder, crown, lift, ankle};
}

inline void cableJoint(juce::Graphics& g, Point tip, float w, float lift,
                       float bottom, float line, Ink track)
{
    seam(g, facet({{.343f*w,tip.y-.238f*lift}, tip, {.657f*w,tip.y-.238f*lift}}, false),
         tip, track, line);
    g.setColour(track);
    g.drawLine(tip.x, tip.y, tip.x, bottom, line*.88f);
}

inline void column(juce::Graphics& g, float w, float h, float head, float foot, Ink track, bool selected)
{
    if constexpr (liteHardware)
    {
        liteStrip(g, w, h, track, selected, false);
        const auto joint = MixerCableGeometry::tip(w, h);
        g.setColour(track);
        g.fillRect(joint.x - 1.f, joint.y, 2.f, h - joint.y);
        return;
    }
    const auto frame = columnFrame(w,h,head,foot);
    const auto tip = MixerCableGeometry::tip(w,h);
    const float shoulder = frame.shoulder, crown = frame.crown, lift = frame.lift, ankle = frame.ankle;
    const float base = tip.y - lift, side = .054f*w, apex = side + shoulder;
    const float line = frame.rim.line, a = frame.rim.corners[0].y;
    const auto outer = frame.rim.path();
    if (flatAndroidFinish())
    {
        flatFrame(g, frame.rim, outer, track, selected);
        cableJoint(g, {tip.x,tip.y}, w, lift, h-a, line, track);
        return;
    }
    g.setGradientFill(charcoal({0.f,a}, {0.f,h}));
    g.fillPath(outer);

    for (bool right : {false, true})
    {
        auto p = [=](float x, float y) { return Point(right ? w-x : x, y); };
        if (shoulder > 0.f)
        {
            const auto bevel = facet({p(a+shoulder,a), p(a,.73f*crown), p(side,crown),
                                      p(side+.32f*shoulder,.75f*crown), p(apex,2*a)});
            g.setGradientFill(charcoal(p(a+shoulder,a), p(side,crown)));
            g.fillPath(bevel);
            g.setColour(Ink(0xb20d0b11));
            g.fillPath(facet({p(side,crown), p(side+.32f*shoulder,.75f*crown), p(apex,2*a),
                               p(.72f*side+.32f*shoulder,.70f*crown)}));
            g.setColour(Ink(0x6bbdb9c0));
            g.drawLine({p(a,.73f*crown), p(side,crown)}, line*.48f);
            g.drawLine({p(a+shoulder,a), p(apex,2*a)}, line*.72f);
        }
        const auto sole = facet({p(a,base+.12f*lift), p(a+ankle,h-a), p(.5f*w,h-a),
                                 p(.5f*w,tip.y), p(.268f*w,base+.65f*lift), p(side,base)});
        g.setGradientFill(charcoal(p(a,base), p(.5f*w,h)));
        g.fillPath(sole);
        const Point hinge = p(.24f*w,base+.71f*lift);
        g.setGradientFill(Ramp(Ink(0x5529282c), p(a,base), Ink(0xa1000000), hinge, false));
        g.fillPath(facet({p(a,base+.12f*lift),p(a+ankle,h-a),hinge}));
        g.setColour(Ink(0x6bbdb9c0));
        g.drawLine({p(a+ankle,h-a),hinge}, line*.42f);
        const auto fillet = facet({p(side,base), p(.268f*w,base+.65f*lift), p(.5f*w,tip.y),
                                   p(.5f*w,tip.y+.51f*(h-tip.y)), p(.24f*w,base+.71f*lift),
                                   p(a,base+.12f*lift)});
        g.setGradientFill(charcoal(p(a,base), p(.5f*w,tip.y)));
        g.fillPath(fillet);
        g.setColour(Ink(0x6bbdb9c0));
        g.drawLine({p(side,crown), p(side,base)}, line*.75f);
    }
    const float knee = side + .32f*shoulder;
    const auto face = facet({{apex,2*a},{w-apex,2*a},{w-knee,.75f*crown},{w-side,crown},
                             {w-side,base},{.732f*w,base+.65f*lift},{tip.x,tip.y},
                             {.268f*w,base+.65f*lift},{side,base},{side,crown},{knee,.75f*crown}});
    enamel(g, face, w, h, line, selected);
    if (shoulder > 0.f)
        for (bool right : {false, true})
        {
            auto p = [=](float x, float y) { return Point(right ? w-x : x, y); };
            const auto bend = p(knee,.75f*crown);
            seam(g, facet({p(apex,2*a), bend, p(side,crown)}, false), bend, track, line);
        }
    // In the smallest dock the end of the V can be only a pixel from the
    // selection outline. Always leave the track's own colour on top.
    perimeter(g, outer, selected, line, track);
    cableJoint(g, {tip.x,tip.y}, w, lift, h-a, line, track);
}
}

inline void headerChassis(juce::Graphics& g, int w, int h, juce::Colour track, bool selected)
{
    if (w < 2 || h < 2) return;
    juce::Graphics::ScopedSaveState save(g);
    bezel::row(g, float(w), float(h), track.withAlpha(1.f), selected, true);
}

inline void chassis(juce::Graphics& g, int w, int h, int head, int foot, bool horizontal,
                    juce::Colour track, bool selected)
{
    if (w < 2 || h < 2) return;
    juce::Graphics::ScopedSaveState save(g);
    if (horizontal)
        bezel::row(g, float(w), float(h), track.withAlpha(1.f), selected);
    else
        bezel::column(g, float(w), float(h), float(head), float(foot), track.withAlpha(1.f), selected);
}
}
