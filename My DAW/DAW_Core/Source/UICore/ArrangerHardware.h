#pragma once
#include "MixerHardware.h"

namespace DAW::hardware
{
// Keep the channel number attached to the real bank position when the
// user hides a folder. A short header favours the name over the number.
inline void headerTitle(juce::Graphics& g, Box area, const juce::String& name, int channel,
                        juce::Colour accent, bool master)
{
    if (area.isEmpty() || !g.clipRegionIntersects(area.getSmallestIntegerContainer())) return;
    const float size = juce::jlimit(8.f, 15.f, juce::jmin(.75f * area.getHeight(),
                                   10.f + .046f * area.getWidth()));
    if (channel > 0 && !master && area.getWidth() >= (channel >= 100 ? 59.f : 51.f))
    {
        auto slot = area.removeFromLeft(size * (channel >= 100 ? 1.83f : 1.34f));
        g.setColour(accent.withMultipliedBrightness(1.18f).interpolatedWith(juce::Colours::white, .09f));
        g.setFont(juce::Font(juce::FontOptions(size, juce::Font::italic | juce::Font::bold)));
        g.drawFittedText(juce::String(channel).paddedLeft('0', 2), slot.toNearestInt(),
                         juce::Justification::centredLeft, 1, .62f);
        area.removeFromLeft(size * .16f);
    }
    g.setFont(juce::Font(juce::FontOptions(size, juce::Font::bold)));
    g.setColour(juce::Colour(0xfff6f6f8));
    g.drawFittedText(name, area.toNearestInt(), juce::Justification::centredLeft, 1, .76f);
}

// These same four rectangles drive invalidation and compositing. Neither
// the waveforms nor the playlist take lanes share the animated area.
template <typename Visitor>
inline void visitHeaderLights(int w, int h, Visitor&& visit)
{
    if (w < 2 || h < 2) return;
    const auto u = headerBevelUnit((float)w, (float)h);
    const float radius = juce::jlimit(4.f, 13.f, u * .21f);
    for (float x : { .134f*u, w-.134f*u })
        for (float y : { .238f*u, h-.238f*u })
            visit(Box(x-radius, y-radius, 2.f*radius, 2.f*radius)
                    .getIntersection(Box(0,0,(float)w,(float)h)));
}

inline float masterLid(juce::uint32 nowMs) noexcept
{
    constexpr float frames[] { 1.f, .52f, .09f, .42f, .86f };
    const auto tick = (nowMs % 6500u) / 58u;
    return tick < 5u ? frames[tick] : 1.f;
}

// TrackRow is already JUCE-buffered. Keep a separate static metal layer
// only while a primary selection or the Master eye can change above it.
// Bound this additional memory at large zoom factors and during resize.
class HeaderFace
{
public:
    void release() { surface = {}; }

    void paint(juce::Graphics& g, int w, int h, juce::Colour tint,
               bool selected, bool animate, float strength)
    {
        if (w < 2 || h < 2) return;
        juce::Graphics::ScopedSaveState save(g);
        const auto density = juce::jlimit(1.f, 4.f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const int px = (int)std::ceil(w*density), py = (int)std::ceil(h*density);
        if (animate && (juce::int64)px * py <= 360000)
        {
            if (!surface.isValid() || scale != density || surface.getWidth() != px
                || surface.getHeight() != py || accent != tint || selection != selected)
            {
                scale = density;
                accent = tint;
                selection = selected;
                surface = juce::Image(juce::Image::ARGB, px, py, true, juce::SoftwareImageType{});
                juce::Graphics metal(surface);
                metal.addTransform(juce::AffineTransform::scale(scale));
                headerChassis(metal, w, h, tint, selected);
            }
            g.setOpacity(1.f);
            g.drawImageTransformed(surface, juce::AffineTransform::scale(1.f/scale));
        }
        else
        {
            release();
            headerChassis(g, w, h, tint, selected);
        }
        if (selected && strength > 0.f)
            visitHeaderLights(w, h, [&](Box b) { champagne::glint(g, b, strength); });
    }
private:
    juce::Image surface;
    float scale = 0.f;
    juce::Colour accent;
    bool selection = false;
};
}
