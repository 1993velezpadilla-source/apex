#pragma once
#include <juce_graphics/juce_graphics.h>
#include <array>

namespace DAW::champagne
{
// The shared presentation clock samples one wall-clock phase for the entire
// selection. The cached rim remains fully visible through the short rest.
struct Pulse
{
    float phase = 0.f, strength = 0.f;

    bool advance(juce::uint32 nowMs) noexcept
    {
        constexpr unsigned movingFrames = 84;
        const auto tick = ((nowMs % 3000u) * 30u) / 1000u;
        const float next = tick < movingFrames ? (float)tick / movingFrames : 0.f;
        if (next == phase) return false;
        phase = next;
        // Two soft flashes during a lap. Fade only the travelling light.
        const float wave = std::sin(phase * juce::MathConstants<float>::twoPi);
        const float fade = juce::jmin(1.f, phase * 28.f, (1.f - phase) * 28.f);
        strength = fade * (.73f + .27f * wave * wave);
        return true;
    }
};

inline juce::Colour highlight() noexcept { return juce::Colour(0xffb8fffa); }

// The entire group stays bright even between glints. Bake the spectrum
// once into the chassis, without changing the track's identifying colour.
inline juce::ColourGradient spectrum(juce::Rectangle<float> bounds)
{
    using Ink = juce::Colour;
    juce::ColourGradient rim(Ink(0xffff397c), bounds.getTopLeft(),
                             Ink(0xffff55d0), bounds.getBottomRight(), false);
    rim.addColour(.14, Ink(0xffff7654));
    rim.addColour(.27, Ink(0xffffeb70));
    rim.addColour(.42, Ink(0xff4dff87));
    rim.addColour(.58, Ink(0xff28fff5));
    rim.addColour(.75, Ink(0xff55abff));
    rim.addColour(.88, Ink(0xffb475ff));
    return rim;
}

inline void contour(juce::Graphics& g, const juce::Path& outer, float line)
{
    if (outer.isEmpty() || line <= 0.f) return;
    using Stroke = juce::PathStrokeType;
    const auto stroke = [&](float width)
    {
        g.strokePath(outer, Stroke(line * width, Stroke::curved, Stroke::rounded));
    };
    auto rim = spectrum(outer.getBounds());
    auto glow = rim;
    glow.multiplyOpacity(.20f);
    g.setGradientFill(glow);
    stroke(10.f);
    stroke(6.f);
    // Dark keyline and white filament keep adjacent, similarly coloured
    // tracks distinguishable even in a 24-pixel-high folded header.
    g.setColour(juce::Colour(0xc8080816));
    stroke(5.9f);
    g.setGradientFill(rim);
    stroke(4.15f);
    g.setColour(juce::Colour(0xd9ffffff));
    stroke(1.25f);
}

// The cut corners are part of the route. Distance along the eight straight
// sections, not the angle from the centre, determines the speed of the light.
struct Rim
{
    using Point = juce::Point<float>;
    using Box = juce::Rectangle<int>;
    std::array<Point, 8> corners;
    float line;

    juce::Path path() const
    {
        juce::Path p;
        p.preallocateSpace(25);
        p.startNewSubPath(corners.front());
        for (size_t i = 1; i < corners.size(); ++i) p.lineTo(corners[i]);
        p.closeSubPath();
        return p;
    }

    struct Span
    {
        Point from, to, tail, head;
        Box area;
    };

    template <class Visit>
    void visit(const Pulse& pulse, Visit draw) const
    {
        if (pulse.strength <= 0.f) return;
        std::array<float, 9> distance{};
        for (size_t i = 0; i < corners.size(); ++i)
            distance[i+1] = distance[i] + corners[i].getDistanceFrom(corners[(i+1) % corners.size()]);
        const float length = distance.back();
        if (length < 1.f) return;
        const float head = pulse.phase * length;
        const float tail = head - .235f * length;
        for (size_t i = 0; i < corners.size(); ++i)
        {
            const float lo = distance[i], hi = distance[i+1];
            const float wrap = lo >= head ? length : 0.f;
            const float start = juce::jmax(lo, tail + wrap);
            const float stop = juce::jmin(hi, head + wrap);
            if (stop <= start || hi - lo < .001f) continue;
            const Point unit = (corners[(i+1) % corners.size()] - corners[i]) / (hi - lo);
            const auto along = [&](float d) { return corners[i] + unit * (d - lo); };
            const auto a = along(start - .55f), b = along(stop + .55f);
            draw(i, Span{a, b, along(tail + wrap), along(head + wrap),
                 juce::Rectangle<float>(a,b).expanded(4.5f * line + 1.f).getSmallestIntegerContainer()});
        }
    }

    // Invalidate the previous light as well as the next one. Keep each rail's
    // damage separate so turning a corner never repaints the centre or meters.
    template <class Invalidate>
    void damage(Pulse before, Pulse after, Box visible, Invalidate repaint) const
    {
        std::array<Box,8> dirty{};
        auto collect = [&](size_t i, const Span& span)
        {
            dirty[i] = dirty[i].getUnion(span.area.getIntersection(visible));
        };
        visit(before, collect);
        visit(after, collect);
        for (const auto& area : dirty)
            if (!area.isEmpty()) repaint(area);
    }

    void paint(juce::Graphics& g, Pulse pulse) const
    {
        visit(pulse, [&](size_t, const Span& s)
        {
            if (!g.clipRegionIntersects(s.area)) return;
            using Ink = juce::Colour;
            // Project the same ramp along each edge, including across the
            // closing corner. Only the leading filament reaches pure white.
            juce::ColourGradient light(Ink(0x00ff228c), s.tail, Ink(0xffffffff), s.head, false);
            light.addColour(.14, Ink(0xe3ff228c));
            light.addColour(.30, Ink(0xffff6230));
            light.addColour(.44, Ink(0xffffeb30));
            light.addColour(.57, Ink(0xff19ff80));
            light.addColour(.70, Ink(0xff00eeff));
            light.addColour(.82, Ink(0xff6966ff));
            light.addColour(.90, Ink(0xffff4bff));
            light.addColour(.96, Ink(0xffffffff));
            light.multiplyOpacity(pulse.strength);
            const juce::Line<float> span(s.from,s.to);
            auto glow = light;
            glow.multiplyOpacity(.38f);
            g.setGradientFill(glow);
            g.drawLine(span, 8.5f * line);
            g.setGradientFill(light);
            g.drawLine(span, 5.2f * line);
        });
    }
};
}
