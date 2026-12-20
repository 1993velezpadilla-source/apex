#pragma once
#include "MixerHardwareImages.h"

namespace DAW::hardware
{
using Box = juce::Rectangle<float>;

inline void image(juce::Graphics& g, const juce::Image& sprite, Box b)
{
    g.setOpacity(1.f);
    g.drawImage(sprite, b, juce::RectanglePlacement::stretchToFit);
}

inline void light(juce::Graphics& g, juce::Colour hue, juce::Line<float> line, float width)
{
    g.setColour(hue.withAlpha(0.16f));
    g.drawLine(line, width * 3.f);
    g.setColour(hue.withAlpha(0.38f));
    g.drawLine(line, width * 1.8f);
    g.setColour(hue);
    g.drawLine(line, width);
}

inline void fader(juce::Graphics& g, Box b, bool horizontal, bool down)
{
    if (b.isEmpty()) return;
    juce::Graphics::ScopedSaveState save(g);
    g.setColour(juce::Colours::black.withAlpha(0.6f));
    g.fillRoundedRectangle(b.reduced(0.8f).translated(0.f, 1.3f), 4.f);
    image(g, horizontal ? horizontalCap() : verticalCap(), b);
    const auto guide = horizontal
        ? juce::Line<float>(b.getCentreX(), b.proportionOfHeight(0.13f) + b.getY(),
                            b.getCentreX(), b.proportionOfHeight(0.87f) + b.getY())
        : juce::Line<float>(b.getX() + b.getWidth() * .15f, b.getCentreY(),
                            b.getRight() - b.getWidth() * .15f, b.getCentreY());
    light(g, juce::Colour(down ? 0xffff87cf : 0xffff168d), guide, down ? 2.f : 1.4f);
}

inline void key(juce::Graphics& g, Box b, const juce::String& label, bool active,
                juce::Colour accent, bool arm, bool hovered)
{
    if (b.isEmpty()) return;
    juce::Graphics::ScopedSaveState save(g);
    image(g, keycap(), b);
    const auto ink = arm ? juce::Colour(0xffff3149) : accent;
    if (active || hovered)
    {
        g.setColour(active ? ink.withAlpha(.36f) : juce::Colours::white.withAlpha(.09f));
        g.fillRoundedRectangle(b.reduced(1.f), 4.f);
        g.setColour(active ? ink : juce::Colours::white.withAlpha(.34f));
        g.drawRoundedRectangle(b.reduced(.6f), 4.f, 1.f);
    }
    const float span = juce::jmin(b.getWidth(), b.getHeight());
    if (arm)
    {
        const float d = span * .39f;
        const auto lamp = b.withSizeKeepingCentre(d, d);
        g.setColour(active ? ink : juce::Colour(0xffc36c76));
        if (active) g.fillEllipse(lamp); else g.drawEllipse(lamp, 1.5f);
        return;
    }
    g.setColour(active ? juce::Colours::white : juce::Colour(0xffeeeef5));
    g.setFont(juce::Font(juce::jlimit(8.f, 15.f, span * .64f), juce::Font::bold));
    g.drawFittedText(label, b.reduced(1.f).toNearestInt(), juce::Justification::centred, 1, .65f);
}

inline void dial(juce::Graphics& g, Box b, float value)
{
    juce::Graphics::ScopedSaveState save(g);
    const auto centre = b.getCentre();
    const float d = juce::jmax(1.f, juce::jmin(b.getWidth(), b.getHeight()) - 5.f);
    const float angle = value * juce::MathConstants<float>::pi * .75f;
    const auto cyan = juce::Colour(0xff17ecff);
    juce::Path scale;
    scale.addCentredArc(centre.x, centre.y, d*.5f + 1.f, d*.5f + 1.f, 0.f, -.98f, .98f, true);
    g.setColour(cyan);
    g.strokePath(scale, juce::PathStrokeType(1.f));
    g.addTransform(juce::AffineTransform::rotation(angle, centre.x, centre.y));
    image(g, panDial(), b.withSizeKeepingCentre(d, d));
    light(g, cyan, {centre.x, centre.y - d*.43f, centre.x, centre.y - d*.16f}, 1.6f);
}

inline void pan(juce::Graphics& g, Box b, float value)
{
    if (b.isEmpty()) return;
    juce::Graphics::ScopedSaveState save(g);
    const auto t = (value + 1.f) * .5f;
    const float h = juce::jlimit(8.f, 25.f, b.getHeight() * .48f);
    const float w = h * .55f;
    const float x = b.getX() + .5f * w, y = b.getY() + b.getHeight() * .48f;
    const float dx = juce::jmax(0.f, b.getWidth() - w), drop = b.getHeight() * .15f;
    juce::Path arc;
    arc.startNewSubPath(x, y);
    arc.quadraticTo(x + .5f * dx, y + 2.f * drop, x + dx, y);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xffff168d), x, y,
                                          juce::Colour(0xffac57ff), x + dx, y, false));
    g.strokePath(arc, juce::PathStrokeType(1.6f));
    const float cx = x + t * dx, cy = y + 4.f * t * (1.f - t) * drop;
    image(g, panThumb(), {cx - .5f*w, cy - .5f*h, w, h});
    light(g, juce::Colour(0xfff4e8ff), {cx, cy - .34f*h, cx, cy + .34f*h}, 1.f);
    const auto text = std::abs(value) < .005f ? juce::String("PAN")
        : juce::String(value < 0.f ? "L " : "R ") + juce::String(juce::roundToInt(100.f * std::abs(value)));
    g.setColour(juce::Colour(0xffe2e2e8));
    g.setFont(juce::Font(juce::jlimit(8.f, 12.f, b.getHeight() * .245f)));
    g.drawFittedText(text, b.withHeight(.34f * b.getHeight()).toNearestInt(), juce::Justification::centred, 1);
}

// Retain the metal shoulders and rails. The centre is clear so PC utility
// controls, folder overlays and the live dB scale can keep their own layout.
inline void frame(juce::Graphics& g, int w, int h, int head, int foot, bool selected)
{
    const auto& src = verticalPlate();
    const int sw = src.getWidth(), sh = src.getHeight();
    const int middle = h - head - foot, rim = juce::jmax(2, w / 20);
    if (middle <= 0 || sw < 20 || sh < 100) return;
    g.setOpacity(1.f);
    if (head > 0)
        g.drawImage(src, 0, 0, w, head, 0, 0, sw, sh * 16 / 100);
    // Clip rather than scale the foot separately. The bevel and cable tip
    // share the same transform, even on an odd-height or partly hidden strip.
    {
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(0, h - foot, w, foot);
        g.drawImage(src, Box(0.f, 0.f, (float)w, (float)h), juce::RectanglePlacement::stretchToFit);
    }
    g.drawImage(src, 0, head, rim, middle, 0, sh/3, sw/20, sh/3);
    g.drawImage(src, w-rim, head, rim, middle, sw-sw/20, sh/3, sw/20, sh/3);
    g.setColour(juce::Colour(selected ? 0xff301321 : 0xff111115));
    g.fillRect(rim, head, w-2*rim, middle);
    if (head <= 0) return;
    const float eyeH = juce::jmin((float)w * .22f, (float)head * .59f);
    image(g, eye(), Box(0.f, head * .30f, (float)w, (float)head * .57f)
                        .withSizeKeepingCentre(2.f*eyeH, eyeH));
}
}
