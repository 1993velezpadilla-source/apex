#pragma once
#include "BubblegumOrbDripCore.h"
#include "../UICore/MixerHardware.h"
#include "../UICore/GraphicsQuality.h"

namespace DAW::orbGlass
{
// The launcher shares the floating panel's optical rim and the native APEX eye.
// All geometry follows the existing motion/level values on the message thread.
inline void drawOrbGlass(juce::Graphics& g, juce::Point<float> centre, float radius,
                         const BubblegumOrbDripCore::DripState& edge,
                         float glow, float light, bool active, double seconds)
{
    const bool detailed = graphics::quality() != graphics::Quality::Low;
    const float x = centre.x, y = centre.y, r = radius;
    const auto pink = juce::Colour(0xffff21ab), cyan = juce::Colour(0xff05eaff);
    const auto white = juce::Colours::white;

    // Interpolate the original liquid edge between samples so the reflection
    // remains continuous at desktop scale factors above 100%.
    constexpr int n = BubblegumOrbDripCore::kNumPoints;
    juce::Point<float> points[n];
    for (int i = 0; i < n; ++i)
    {
        const auto a = float(i) * (juce::MathConstants<float>::twoPi / n);
        const auto dr = r + edge.displacements[i];
        points[i] = { x + dr * std::cos(a), y + dr * std::sin(a) };
    }
    juce::Path shell;
    shell.preallocateSpace(n * 5 + 4);
    shell.startNewSubPath((points[n - 1] + points[0]) * 0.5f);
    for (int i = 0; i < n; ++i)
        shell.quadraticTo(points[i], (points[i] + points[(i + 1) % n]) * 0.5f);
    shell.closeSubPath();

    if (detailed)
    {
        g.setColour(juce::Colours::black.withAlpha(.42f));
        g.fillPath(shell, juce::AffineTransform::translation(0.f, 1.8f));
    }
    juce::ColourGradient gel(juce::Colour(0xf40a081d), x, y,
                             juce::Colour(0xff482688), x, y + r, true);
    gel.addColour(.68, juce::Colour(0xf00e0c24));
    gel.addColour(.89, juce::Colour(0xfd211448));
    g.setGradientFill(gel);
    g.fillPath(shell);

    auto refraction = [&](juce::Colour c, float dx, float dy, float reach)
    {
        const float px = x + r * dx, py = y + r * dy;
        g.setGradientFill(juce::ColourGradient(c, px, py, c.withAlpha(0.f), px + r * reach, py, true));
        g.fillPath(shell);
    };
    refraction(pink.withAlpha(.82f), -.76f, -.64f, .8f);
    refraction(cyan.withAlpha(.78f),  .7f,   .73f, .69f);
    refraction(pink.withAlpha(.26f + light), 0.f, .11f, .55f);

    juce::ColourGradient rim(pink, x - .8f * r, y - .55f * r,
                             cyan, x + .8f * r, y + .55f * r, false);
    rim.addColour(.29, juce::Colour(0xffec4bff));
    rim.addColour(.54, juce::Colour(0xff9875ff));
    rim.addColour(.77, juce::Colour(0xff4783ff));
    if (detailed)
    {
        auto bloom = rim;
        bloom.multiplyOpacity(.04f + .14f * glow);
        g.setGradientFill(bloom);
        g.strokePath(shell, juce::PathStrokeType(4.8f));
        g.strokePath(shell, juce::PathStrokeType(2.65f));
    }
    g.setGradientFill(rim);
    g.strokePath(shell, juce::PathStrokeType(active ? 1.55f : 1.15f));

    // The fine orbit and small reflections catch light on opposite edges.
    juce::Path orbit;
    orbit.addEllipse(x - .84f*r, y - .34f*r, 1.68f*r, .68f*r);
    rim.multiplyOpacity(.57f + glow * .45f);
    g.setGradientFill(rim);
    g.strokePath(orbit, juce::PathStrokeType(.74f), juce::AffineTransform::rotation(-.34f, x, y));
    for (int i : {19, 4})
    {
        const auto p = points[i];
        g.setGradientFill(juce::ColourGradient(white, p.x, p.y, juce::Colours::transparentWhite,
                                             p.x + r * .27f, p.y, true));
        g.strokePath(shell, juce::PathStrokeType(1.55f));
        const auto tint = i == 19 ? pink : cyan;
        const float spread = r * .23f;
        g.setGradientFill(juce::ColourGradient(tint.withAlpha(.45f), p.x, p.y,
                                               tint.withAlpha(0.f), p.x + spread, p.y, true));
        g.fillEllipse(p.x - spread, p.y - spread, 2.f * spread, 2.f * spread);
        g.setColour(white);
        g.fillEllipse(p.x - .88f, p.y - .88f, 1.76f, 1.76f);
    }
    // Reuse the vector mixer emblem so fractional DPI and blink frames stay crisp.
    const float phase = static_cast<float>(std::fmod(seconds, 5.8));
    const float open = juce::jlimit(.09f, 1.f, std::abs(phase - 5.56f) / .15f);
    hardware::apexEye(g, { x - .69f*r, y - .32f*r, 1.38f*r, .69f*r }, open);
}
}
