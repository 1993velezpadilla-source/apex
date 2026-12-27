#pragma once

#include <JuceHeader.h>
#include "BubblegumSendGeometry.h"
#include <algorithm>
#include <array>
#include <cmath>

// Message-thread paint only. No graph, clocks, trigger or gesture state here.
namespace DAW::MixerRoutingArt
{
using Point = juce::Point<float>;
using Ink = juce::Colour;

#if defined(APEX_LITE) && APEX_LITE
inline constexpr bool liteRouting = true;
#else
inline constexpr bool liteRouting = false;
#endif

inline bool finitePoint(Point p) noexcept
{
    return std::isfinite(p.x) && std::isfinite(p.y);
}

// The lower curve and its short vertical leads share one arc-length axis.
// A pulse and the chain links both follow the exact path used by the wire.
struct Curve
{
    static constexpr int steps = 32;
    Point a, p, b, c, q, d;
    std::array<float, steps + 1> distance{};
    float length = 0.f;

    Curve(Point from, Point to, float bottomY, bool isChain,
          int sideA=0, int sideB=0, float mixerBottom=0.f) noexcept
        : a(from), p(from), q(to), d(to)
    {
        const float dx = d.x - a.x;
        const bool lateral = sideA != 0 || sideB != 0;
        if (lateral)
        {
            // Drop vertically down the outside wall, including a stacked SRC
            // socket. Only start turning once clear of the mixer. A visible
            // strip retains its real jack, directly above its end of the arc.
            const float lip = std::min(bottomY - 8.f, mixerBottom + 2.f);
            p.y = q.y = std::max({a.y, d.y, lip});
        }
        const float lower = std::max(p.y, q.y);
        const float room = std::max(0.f, bottomY - lower - 8.f);
        // Leave visible separation when a channel has both types of route.
        const float wanted = (isChain ? 27.f : 15.f) + std::abs(dx) * (isChain ? .155f : .119f);
        const float drop = std::min(wanted, room * (isChain ? 1.f : .76f));
        const float bend = lateral ? 0.f : (isChain ? .155f : .215f);
        // The combined weight of the two control points never exceeds 3/4.
        const float controlY = lower + drop * (4.f / 3.f);
        b = {p.x + bend * dx, controlY};
        c = {q.x - bend * dx, controlY};
        Point prev = p;
        length = distance[0] = p.y - a.y;
        for (int i = 1; i <= steps; ++i)
        {
            const Point pt = cubic((float)i / steps);
            const Point delta = pt - prev;
            length += std::sqrt(delta.x * delta.x + delta.y * delta.y);
            distance[(size_t)i] = length;
            prev = pt;
        }
        length += q.y - d.y;
    }

    void trace(juce::Path& wire) const
    {
        wire.startNewSubPath(a);
        if (a.y != p.y) wire.lineTo(p);
        wire.cubicTo(b,c,q);
        if (q.y != d.y) wire.lineTo(d);
    }

    Point cubic(float t) const noexcept
    {
        const float s = 1.f - t;
        return p*(s*s*s) + b*(3.f*s*s*t) + c*(3.f*s*t*t) + q*(t*t*t);
    }

    Point at(float fraction) const noexcept
    {
        if (fraction <= 0.f || length < .001f) return a;
        if (fraction >= 1.f) return d;
        const float px = length * fraction;
        if (px <= distance.front()) return {a.x, a.y + px};
        if (px >= distance.back()) return {d.x, d.y + (length - px)};
        const auto iter = std::lower_bound(distance.begin()+1, distance.end(), px);
        const size_t i = (size_t)(iter - distance.begin());
        const float offset = (px - distance[i-1]) / std::max(.00001f, distance[i] - distance[i-1]);
        return cubic(((float)i - 1.f + offset) / steps);
    }

    Point tangent(float t) const noexcept
    {
        const auto v = at(t + .0025f) - at(t - .0025f);
        const float size = std::sqrt(v.x*v.x + v.y*v.y);
        return size > .0001f ? v * (1.f/size) : Point{1.f,0.f};
    }
};

inline void stroke(juce::Graphics& g, const juce::Path& path, Ink colour, float width)
{
    g.setColour(colour);
    g.strokePath(path, juce::PathStrokeType(width, juce::PathStrokeType::curved,
                                            juce::PathStrokeType::rounded));
}

inline void disc(juce::Graphics& g, Point p, float r, Ink colour)
{
    g.setColour(colour);
    g.fillEllipse(p.x-r,p.y-r,2.f*r,2.f*r);
}

// Send level in linear gain. The top tick is exactly unity, independent of
// dial size. Bypassing retains both the setting and the position of the index.
inline void sendDial(juce::Graphics& g, Point centre, float radius, float gain,
                     bool bypassed, bool highlighted, Ink tint = Ink(0xffae6aff))
{
    if (!finitePoint(centre) || !std::isfinite(radius) || radius < 3.f) return;
    const float value = std::isfinite(gain) ? std::clamp(gain, 0.f, 2.f) : 0.f;
    constexpr float extent = -BubblegumGlass::startAngle;
    const float angle = BubblegumGlass::angleForGain(value);
    const float x = centre.x, y = centre.y, r = radius;
    const Point axis{std::sin(angle), -std::cos(angle)};
    // The default violet material is unchanged. The Master and custom
    // cable accents use the very same tint as the actual socket and wire.
    const bool violet = tint == Ink(0xffae6aff);
    const Ink rim = bypassed ? Ink(0xff837e99)
        : violet ? Ink(highlighted ? 0xffe2beff : 0xffb97bff)
        : highlighted ? tint.interpolatedWith(juce::Colours::white,.27f) : tint;
    const Ink light = bypassed ? Ink(0xffc2bfd1) : Ink(0xfffaf2ff);
    disc(g,centre,r,Ink(liteRouting ? 0xff252833 : 0xff080611));
    const auto sweep = [&](float end, Ink colour, float width)
    {
        juce::Path arc;
        arc.addCentredArc(x,y,.88f*r,.88f*r,0.f,-extent,end,true);
        stroke(g,arc,colour,width);
    };
    const Ink base = Ink(0xff100e1c);
    sweep(extent, violet || bypassed ? Ink(0xff3f3758)
                                    : base.interpolatedWith(tint,.26f),.126f*r);
    if (value > .0001f)
    {
        if (!liteRouting && highlighted && !bypassed)
            sweep(angle,rim.withAlpha(.26f),.235f*r);
        sweep(angle,rim,.143f*r);
    }
    disc(g,centre + Point{0.f,-.88f*r},.056f*r,light);
    if constexpr (liteRouting)
    {
        g.setColour(light);
        g.drawLine({centre + axis * (.21f*r), centre + axis * (.55f*r)}, .126f*r);
        disc(g, centre + axis * (.88f*r), .088f*r, light);
        return;
    }
    // A narrow turned-metal edge and a recessed, softly lit face.
    const auto metal = [&](float size, const juce::ColourGradient& gradient)
    {
        g.setGradientFill(gradient);
        g.fillEllipse(x-size,y-size,2.f*size,2.f*size);
    };
    juce::ColourGradient steel(light,x-.63f*r,y-.56f*r,Ink(0xff57436e),x+.6f*r,y+.62f*r,false);
    steel.addColour(.26,Ink(0xff615a78));
    steel.addColour(.50,Ink(0xff241f36));
    steel.addColour(.79,rim);
    metal(.735f*r,steel);
    disc(g,centre,.673f*r,Ink(0xff0b0915));
    const auto top = bypassed ? Ink(0xff5d5a66)
        : violet ? Ink(highlighted ? 0xffab79e6 : 0xff835bb9)
        : base.interpolatedWith(rim,highlighted ? .94f : .76f);
    const auto middle = bypassed ? Ink(0xff373641)
        : violet ? Ink(highlighted ? 0xff654591 : 0xff482e70)
        : base.interpolatedWith(tint,highlighted ? .55f : .39f);
    juce::ColourGradient face(top, x-.24f*r,y-.59f*r,
        violet || bypassed ? Ink(0xff18122c) : base.interpolatedWith(tint,.09f),
        x+.22f*r,y+.58f*r,false);
    face.addColour(.48,middle);
    metal(.622f*r,face);
    juce::Path index;
    index.startNewSubPath(centre+axis*(.21f*r));
    index.lineTo(centre+axis*(.55f*r));
    stroke(g,index,Ink(0xff241733),.18f*r);
    stroke(g,index,light,.126f*r);
    disc(g,centre+axis*(.88f*r),.088f*r,light);
}

inline void socket(juce::Graphics& g, Point p, Ink tint, float opacity, bool active)
{
    const float r = active ? 9.f : 6.5f;
    if constexpr (liteRouting)
    {
        disc(g, p, r, tint.withAlpha(opacity));
        disc(g, p, r*.6f, Ink(active ? 0xffe1e5ee : 0xff15171e).withAlpha(opacity));
        return;
    }
    if (active) disc(g,p,r+2.5f,tint.withAlpha(.23f * opacity));
    disc(g,p,r,Ink(0xff06091b).withAlpha(.96f * opacity));
    disc(g,p,r*.86f,tint.withAlpha(opacity));
    disc(g,p,r*.60f,Ink(0xff100e25).withAlpha(opacity));
    if (active)
        disc(g,p,r*.38f,tint.interpolatedWith(juce::Colours::white,.58f).withAlpha(opacity));
    disc(g,p + Point{-.30f*r,-.66f*r},r*.15f,juce::Colours::white.withAlpha(.92f * opacity));
}

inline void outputSocket(juce::Graphics& g, Point p)
{
    const juce::Rectangle<float> body(p.x-12.f,p.y-9.f,24.f,18.f);
    g.setColour(Ink(0xff0c0c20));
    g.fillRoundedRectangle(body,5.f);
    g.setColour(Ink(0xff72fff0));
    g.drawRoundedRectangle(body,5.f,1.6f);
    g.drawLine(p.x-5.f,p.y-2.f,p.x,p.y+3.f,2.f);
    g.drawLine(p.x+5.f,p.y-2.f,p.x,p.y+3.f,2.f);
}

inline void destinationSocket(juce::Graphics& g, Point p, bool sc, bool connected, bool active,
                              bool hot, float pulse, Ink send)
{
    const auto tint = sc ? Ink(0xff48c8ff) : send.brighter(.35f);
    const auto ring = hot ? Ink(0xfffaffff) : connected ? tint : Ink(0xffa8aab7);
    const float r = connected || hot ? 12.5f : 10.5f;
    if (pulse > .01f) disc(g,p,r+3.f,tint.withAlpha(.42f*pulse));
    disc(g,p,r+1.f,Ink(0xff090819));
    disc(g,p,r,ring);
    disc(g,p,r-1.8f,active ? tint.darker(1.1f) : Ink(0xff262537));
    g.setColour(connected || hot ? Ink(0xffffffff) : ring);
    if (sc)
    {
        g.setFont(juce::Font(10.f,juce::Font::bold));
        g.drawText("SC",juce::Rectangle<float>(p.x-11.f,p.y-8.f,22.f,16.f),juce::Justification::centred,false);
    }
    else
    {
        g.drawLine(p.x-4.4f,p.y,p.x+4.4f,p.y,1.9f);
        if (!connected) g.drawLine(p.x,p.y-4.4f,p.x,p.y+4.4f,1.9f);
    }
}

inline void emptySocket(juce::Graphics& g, Point p, bool highlight)
{
    const auto ink = Ink(highlight ? 0xffdefff9 : 0xffacb3c1);
    disc(g,p,10.f,Ink(0xe6070910));
    disc(g,p,8.5f,ink);
    disc(g,p,6.9f,Ink(highlight ? 0xff315861 : 0xff242735));
    g.setColour(ink);
    g.drawLine(p.x-3.6f,p.y,p.x+3.6f,p.y,1.5f);
    g.drawLine(p.x,p.y-3.6f,p.x,p.y+3.6f,1.5f);
}

// A directed, tapered// A directed, tapered light ribbon. Clip the tail in arc space as the light
// leaves the source and fade at the receiver before the next launch.
inline void pulse(juce::Graphics& g, const Curve& curve, Ink tint, float scale,
                  float seconds, float alpha)
{
    const float period = std::clamp(.56f + curve.length / 480.f, .78f, 2.6f);
    const float ticks = seconds / period;
    const float progress = (ticks - std::floor(ticks)) * 1.12f;
    if (progress > 1.f) return;
    const float strength = std::min({1.f, progress * 18.f, (1.f-progress) * 16.f});
    alpha *= strength;
    if (alpha <= 0.f) return;
    const float span = std::clamp(curve.length * .235f, 19.f, 95.f) / curve.length;
    const float tail = std::max(0.f,progress - span);
    const Point head = curve.at(progress);
    const auto light = tint.interpolatedWith(juce::Colours::white,.87f);
    if constexpr (liteRouting)
    {
        disc(g, head, 3.8f*scale, light.withAlpha(alpha));
        return;
    }
    juce::Path streak;
    std::array<Point, 11> returnEdge;
    streak.startNewSubPath(curve.at(tail));
    for (int i=1; i<=10; ++i)
    {
        const float u = (float)i * .1f;
        const float t = tail + (progress-tail)*u;
        const auto p = curve.at(t), dir = curve.tangent(t);
        const auto n = Point{-dir.y,dir.x} * ((.1f + 2.95f*u*u)*scale);
        streak.lineTo(p+n);
        returnEdge[(size_t)i] = p-n;
    }
    for (int i=10; i>0; --i) streak.lineTo(returnEdge[(size_t)i]);
    streak.closeSubPath();
    // An elongated bloom follows the velocity vector, never the screen X axis.
    stroke(g,streak,tint.withAlpha(.15f*alpha), 7.8f*scale);
    stroke(g,streak,tint.withAlpha(.68f*alpha), 3.5f*scale);
    disc(g,head,9.8f*scale,tint.withAlpha(.14f * alpha));
    disc(g,head,7.6f*scale,tint.withAlpha(.28f * alpha));
    disc(g,head,5.8f*scale,tint.withAlpha(.52f * alpha));
    g.setColour(light.withAlpha(.98f*alpha));
    g.fillPath(streak);
    disc(g,head,4.0f*scale,light.withAlpha(.94f*alpha));
    disc(g,head,2.65f*scale,juce::Colours::white.withAlpha(alpha));
    // Receiver briefly blooms on arrival; route state is unchanged.
    if (progress > .92f)
        disc(g,curve.d,7.5f,tint.withAlpha(alpha * (progress-.92f)*6.f));
}

// Desktop can composite only the moving light over a cached static cable.
inline void sendPulse(juce::Graphics& g, Point from, Point to, float bottomY, Ink tint,
                      float thickness, float seconds, float opacity=1.f,
                      int sideA=0, int sideB=0, float mixerBottom=0.f)
{
    if (!finitePoint(from) || !finitePoint(to) || !std::isfinite(bottomY)
        || !std::isfinite(seconds) || from == to) return;
    const Curve curve(from,to,bottomY,false,sideA,sideB,mixerBottom);
    if (curve.length > 12.f)
        pulse(g,curve,tint,std::clamp(thickness,.66f,1.65f),seconds,std::clamp(opacity,0.f,1.f));
}

inline void send(juce::Graphics& g, Point from, Point to, float bottomY, Ink tint,
                 float thickness, bool active, float seconds, bool reducedMotion,
                 float opacity=1.f, int sideA=0, int sideB=0, float mixerBottom=0.f)
{
    if (!finitePoint(from) || !finitePoint(to) || !std::isfinite(bottomY) || from == to) return;
    const Curve curve(from,to,bottomY,false,sideA,sideB,mixerBottom);
    const float scale = std::clamp(thickness, .66f, 1.65f) * (active ? 1.f : .72f);
    const float alpha = std::clamp(opacity, 0.f, 1.f) * (active ? 1.f : .42f);
    juce::Path wire;
    curve.trace(wire);
    if constexpr (!liteRouting)
    {
        if (active) stroke(g,wire,tint.withAlpha(.13f*alpha),9.f*scale);
        stroke(g,wire,Ink(0xff08041a).withAlpha(.91f*alpha),6.f*scale);
    }
    stroke(g,wire,tint.withAlpha(.98f*alpha),3.85f*scale);
    if (active)
    {
        if constexpr (!liteRouting)
            stroke(g,wire,tint.interpolatedWith(juce::Colours::white,.48f).withAlpha(.70f*alpha),1.12f*scale);
        if (!reducedMotion && std::isfinite(seconds) && curve.length > 12.f)
            pulse(g,curve,tint,scale,seconds,alpha);
    }
    socket(g,from,tint,alpha,active);
    socket(g,to,tint,alpha,active);
}

// Rounded capsule in the local tangent frame. Two related sets of links,
// one facing the viewer and one turned edge-on, overlap by about a third.
inline void link(juce::Path& ring, juce::Path& specular, Point centre, Point axis,
                 float radius, float halfLength)
{
    const Point side{-axis.y,axis.x};
    const Point n = side*radius, cap = axis * (radius * (4.f/3.f));
    const Point l = centre-axis*(halfLength-radius), r = centre+axis*(halfLength-radius);
    ring.startNewSubPath(l-n);
    ring.lineTo(r-n);
    ring.cubicTo(r-n+cap,r+n+cap,r+n);
    ring.lineTo(l+n);
    ring.cubicTo(l+n-cap,l-n-cap,l-n);
    ring.closeSubPath();
    // Specular edge stays above the link even when routing right-to-left.
    const Point top = axis.x >= 0.f ? n * -1.f : n;
    specular.startNewSubPath(l+top);
    specular.lineTo(r+top);
}

inline void chain(juce::Graphics& g, Point from, Point to, float bottomY,
                  float thickness, bool active, float opacity=1.f,
                  int sideA=0, int sideB=0, float mixerBottom=0.f)
{
    if (!finitePoint(from) || !finitePoint(to) || !std::isfinite(bottomY) || from == to) return;
    const Curve curve(from,to,bottomY,true,sideA,sideB,mixerBottom);
    const auto blue = Ink(0xff51d9ff);
    const float alpha = std::clamp(opacity,0.f,1.f) * (active ? 1.f : .42f);
    const float scale = std::clamp(thickness,.72f,1.45f);
    if constexpr (liteRouting)
    {
        // Keep sidechains distinguishable even if the send is also cyan.
        // Follow the same arc-length positions with one dashed path.
        const int count = (int)std::clamp(std::ceil(curve.length / (12.f * scale)), 1.f, 112.f);
        juce::Path dashes;
        dashes.preallocateSpace(count * 6);
        for (int i = 0; i < count; ++i)
        {
            dashes.startNewSubPath(curve.at(float(i) / count));
            dashes.lineTo(curve.at((float(i) + .62f) / count));
        }
        stroke(g, dashes, blue.withAlpha(alpha), 2.8f*scale);
        socket(g,from,blue,alpha,active);
        socket(g,to,blue,alpha,active);
        return;
    }
    const float pitch = 9.5f*scale;
    const int count = (int)std::clamp(std::round(curve.length / pitch), 1.f, 112.f);
    const float half = std::max(4.2f*scale, curve.length/(2.f*count)+1.85f*scale);
    // All strokes are batched independent of the number of individual links.
    juce::Path bridges;
    bridges.preallocateSpace((count/2+1)*6);
    for (int face=0; face<2 && face<count; ++face)
    {
        juce::Path rings, glints;
        rings.preallocateSpace((count/2+1)*32);
        glints.preallocateSpace((count/2+1)*6);
        for (int i=face; i<count; i+=2)
        {
            const float t = ((float)i+.5f) / count;
            const auto middle = curve.at(t);
            const auto axis = curve.tangent(t);
            link(rings,glints,middle,axis,(face ? 3.35f : 1.22f)*scale,half);
            if (face == 0)
            {
                // Bring half the thin link back in front of the adjoining
                // ring so that each pair visibly passes through the next.
                bridges.startNewSubPath(middle-axis*(half-.8f*scale));
                bridges.lineTo(middle+axis*(half-.8f*scale));
            }
        }
        stroke(g,rings,Ink(0xff030e27).withAlpha(.95f*alpha),3.7f*scale);
        stroke(g,rings,(face ? blue : Ink(0xff1795ef)).withAlpha(alpha),1.95f*scale);
        stroke(g,glints,Ink(0xffddfaff).withAlpha(.95f*alpha),.9f*scale);
    }
    stroke(g,bridges,Ink(0xff052349).withAlpha(.98f*alpha),3.f*scale);
    stroke(g,bridges,Ink(0xff7feaff).withAlpha(alpha),1.42f*scale);
    socket(g,from,blue,alpha,active);
    socket(g,to,blue,alpha,active);
}
}
