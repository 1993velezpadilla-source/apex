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
    g.setGradientFill(rim);
    stroke(3.25f);
    g.setColour(juce::Colour(0x9effffff));
    stroke(.88f);
}

// Only the tiny reflections animate. Each call paints exactly the rectangle
// invalidated by the owner and leaves the still outline visible at rest.
inline void glint(juce::Graphics& g, juce::Rectangle<float> hotspot, float strength)
{
    if (strength <= 0.f || hotspot.isEmpty()
        || !g.clipRegionIntersects(hotspot.getSmallestIntegerContainer())) return;
    g.setGradientFill(juce::ColourGradient(highlight().withAlpha(.40f * juce::jmin(1.f, strength)),
                                          hotspot.getCentre(), highlight().withAlpha(0.f),
                                          hotspot.getCentre().withX(hotspot.getRight()), true));
    g.fillRect(hotspot);
}
}
