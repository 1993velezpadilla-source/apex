#pragma once
#include <juce_graphics/juce_graphics.h>

namespace DAW::champagne
{
// One clock for all visible headers. Two smooth lobes followed by a true
// rest allow the UI to skip invalidations while the edges are stationary.
inline constexpr float heartbeat(juce::uint32 nowMs) noexcept
{
    const auto ms = nowMs % 1600u;
    if (ms >= 1040u) return 0.f;
    const auto lobe = [](float phase)
    {
        const auto t = phase <= .5f ? 2.f * phase : 2.f * (1.f - phase);
        return t * t * (3.f - 2.f * t);
    };
    return ms < 480u ? lobe(float(ms) / 480.f)
                     : .54f * lobe(float(ms - 480u) / 560.f);
}

// Quantise both the panel and the arranger to the same 15 Hz phases,
// regardless of the display refresh rate. Never repaint a steady sample.
struct Pulse
{
    float strength = 0.f;

    bool advance(juce::uint32 nowMs) noexcept
    {
        const auto frame = ((nowMs % 1600u) * 24u) / 1600u;
        const float next = heartbeat((frame * 1600u + 12u) / 24u);
        if (next == strength) return false;
        strength = next;
        return true;
    }
};

inline juce::Colour gold() noexcept { return juce::Colour(0xffffd58b); }

// Baked into the stationary frame. Preserve the track's own inlaid colour,
// with a warm recessed edge and fine specular line above the brushed metal.
inline void contour(juce::Graphics& g, const juce::Path& outer, float line)
{
    if (outer.isEmpty() || line <= 0.f) return;
    using Stroke = juce::PathStrokeType;
    using Colour = juce::Colour;
    const auto stroke = [&](float width)
    {
        g.strokePath(outer, Stroke(line * width, Stroke::curved, Stroke::rounded));
    };
    const auto bounds = outer.getBounds();
    g.setColour(Colour(0x25ffb13b));
    stroke(6.6f);
    g.setColour(Colour(0x60ffa839));
    stroke(3.7f);
    g.setColour(Colour(0xffc88a35));
    stroke(2.1f);
    juce::ColourGradient rim(Colour(0xfffff6d7), bounds.getTopLeft(),
                             gold(), bounds.getBottomRight(), false);
    rim.addColour(.20, gold());
    rim.addColour(.44, Colour(0xfffff6de));
    rim.addColour(.68, Colour(0xffffd07a));
    rim.addColour(.87, Colour(0xffffefba));
    g.setGradientFill(rim);
    stroke(1.35f);
}

// Only the tiny reflections animate. Each call paints exactly the rectangle
// invalidated by the owner and leaves the still outline visible at rest.
inline void glint(juce::Graphics& g, juce::Rectangle<float> hotspot, float strength)
{
    if (strength <= 0.f || hotspot.isEmpty()
        || !g.clipRegionIntersects(hotspot.getSmallestIntegerContainer())) return;
    g.setGradientFill(juce::ColourGradient(gold().withAlpha(.40f * juce::jmin(1.f, strength)),
                                          hotspot.getCentre(), gold().withAlpha(0.f),
                                          hotspot.getCentre().withX(hotspot.getRight()), true));
    g.fillRect(hotspot);
}
}
