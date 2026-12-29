#pragma once
#include "GraphicsQuality.h"
#include "ApexLitePaint.h"
#include <juce_graphics/juce_graphics.h>
#include <cmath>

namespace DAW::fxglass
{
    namespace hologram
    {
        inline void glow (juce::Graphics& g, float x, float y, float radius, juce::Colour colour)
        {
            juce::ColourGradient light (colour, x, y, colour.withAlpha (0.f), x + radius, y, true);
            light.addColour (.42, colour.withMultipliedAlpha (.35f));
            g.setGradientFill (light);
            g.fillEllipse (x - radius, y - radius, 2 * radius, 2 * radius);
        }

        inline void orbit (juce::Graphics& g, float y, float radius, float phase, float alpha)
        {
            using juce::Colour;
            const float ry = radius * .29f;
            juce::ColourGradient ring (Colour (0xffce39ff), -radius, y, Colour (0xff9046ff), radius, y, false);
            ring.addColour (.45, Colour (0xff7326c0).withMultipliedAlpha (.24f));
            ring.multiplyOpacity (alpha);
            g.setGradientFill (ring);
            g.drawEllipse (-radius, y - ry, radius * 2.f, ry * 2.f, 1.25f);
            for (float t : { .66f, 2.22f, 3.57f, 5.84f })
            {
                const float x = radius * std::cos (t + phase);
                const float v = y + ry * std::sin (t + phase);
                glow (g, x, v, 11.f, Colour (x > 0.f ? 0xff7a49ff : 0xffde37ff).withAlpha (alpha));
                g.setColour (Colour (0xffd791ff).withAlpha (alpha));
                g.drawLine (x - 5.f, v + 1.8f, x + 5.f, v - 1.8f, 1.f);
                g.setColour (Colour (0xffffdcff).withAlpha (juce::jmin (1.f, 2.f * alpha)));
                g.fillEllipse (x - 1.6f, v - 1.6f, 3.2f, 3.2f);
            }
        }
    }

    // The projector sits under the seal's seed. Its height follows the ignition animation.
    inline void beam (juce::Graphics& g, juce::Point<float> top, juce::Point<float> base, float phase = 0.f)
    {
        using namespace juce;
        if (::DAW::graphics::isLite())
        {
            g.setColour(lite::rose);
            g.drawLine({top,base},1.5f);
            return;
        }
        const float height = base.y - top.y;
        if (height < 1.f) return;
        Graphics::ScopedSaveState save (g);
        g.addTransform (AffineTransform::scale (height / 190.f).translated (base.x, base.y));
        const float breath = std::sin (phase * 2.f);
        {
            Graphics::ScopedSaveState ground (g);
            g.addTransform (AffineTransform::scale (1.f, .17f).translated (0.f, 14.f));
            hologram::glow (g, 0.f, 0.f, 100.f, Colour (0xcc6914fa));
            hologram::glow (g, 0.f, 0.f, 43.f, Colour (0xddc04dff));
            hologram::glow (g, 0.f, 0.f, 20.f, Colour (0xb2ffb3ff));
            for (float r : { 18.f, 32.f, 46.f, 61.f, 77.f })
            {
                g.setColour (Colour (0xffdf89ff).withAlpha (3.f / r));
                g.drawEllipse (-r, -r, r * 2.f, r * 2.f, 2.f);
            }
        }
        hologram::glow (g, 0.f, 0.f, 76.f, Colour (0x807829ff));
        const float dx = (top.x - base.x) * 190.f / height;
        auto ray = [&] (float left, float right, float intensity)
        {
            Path p;
            p.addTriangle (0.f, 6.f, dx + left, -166.f, dx + right, -166.f);
            ColourGradient light (Colour (0xffb341ff).withAlpha (intensity), 0.f, 0.f,
                                  Colour (0x00633cff), 0.f, -150.f, false);
            light.addColour (.67, Colour (0xff6532ff).withAlpha (.10f * intensity));
            g.setGradientFill (light);
            g.fillPath (p);
        };
        ray (-149.f, 149.f, .26f);
        ray (-109.f, 109.f, .19f);
        ray (-131.f, -85.f, .14f);
        ray (62.f, 98.f, .12f);
        ray (-57.f + 12.f * breath, -19.f, .20f);
        ray (6.f, 43.f + 17.f * breath, .15f);
        hologram::glow (g, 0.f, 0.f, 29.f, Colour (0xbbce68ff));
        g.setGradientFill (ColourGradient (Colour (0xfffdd6ff), -4.f, -6.f,
                                           Colour (0xff8d28ff), 6.f, 6.f, true));
        g.fillEllipse (-11.f, -11.f, 22.f, 22.f);
        g.setColour (Colour (0xccfdd4ff));
        g.drawEllipse (-11.f, -11.f, 22.f, 22.f, 1.3f);
    }

    // Bounds describe the lids. Keep the orbit and iris round as the lids blink.
    // Gaze is a displacement in panel pixels, before the artwork transform.
    inline void eye (juce::Graphics& g, juce::Rectangle<float> bounds, float phase = 0.f,
                     juce::Point<float> gaze = {})
    {
        using namespace juce;
        if (bounds.isEmpty()) return;
        Graphics::ScopedSaveState save (g);
        if (::DAW::graphics::isLite())
        {
            lite::eye(g,bounds,gaze);
            return;
        }
        const float unit = bounds.getWidth() / 240.f;
        const bool mini = bounds.getWidth() <= 38.f;
        g.addTransform (AffineTransform::scale (unit).translated (bounds.getCentreX(), bounds.getCentreY()));
        if (! mini)
        {
            hologram::orbit (g, -21.f, 222.f, .11f * phase, .38f);
            hologram::orbit (g, 29.f, 179.f, -.16f * phase, .21f);
            hologram::glow (g, -45.f, 0.f, 98.f, Colour (0x36f00095));
            hologram::glow (g, 56.f, -3.f, 82.f, Colour (0x3d6324ff));
        }

        const float openness = bounds.getHeight() / (94.f * unit);
        const auto blink = AffineTransform::scale (1.f, openness);
        Path aperture;
        aperture.startNewSubPath (-99.f, 0.f);
        aperture.quadraticTo (0.f, -63.f, 99.f, 0.f);
        aperture.quadraticTo (0.f, 72.f, -99.f, 0.f);
        aperture.closeSubPath();
        aperture.applyTransform (blink);
        g.setGradientFill (ColourGradient (Colour (0xff080418), 0.f, -7.f,
                                           Colour (0xff59044c), 0.f, 39.f, false));
        g.fillPath (aperture);
        {
            Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (aperture);
            const float x = gaze.x / unit, y = gaze.y / unit - 5.f;
            ColourGradient iris (Colour (0xffed2cff), x, y + 42.f, Colour (0xff160433), x, y - 16.f, true);
            iris.addColour (.41, Colour (0xff9406fc));
            iris.addColour (.74, Colour (0xff4605ab));
            g.setGradientFill (iris);
            g.fillEllipse (x - 45.f, y - 45.f, 90.f, 90.f);
            hologram::glow (g, x, y, 21.f, Colour (0xff0e0025));
            hologram::glow (g, x, y - 13.f, 27.f, Colour (0xff11002f));
            hologram::glow (g, x - 2.f, y - 15.f, 23.f, Colour (0xffec9dff));
            ColourGradient glint (Colour (0xfffef4ff), x - 2.f, y - 16.f,
                                  Colour (0x004c0078), x - 2.f, y - 1.f, true);
            glint.addColour (.48, Colour (0xfff9e2ff));
            glint.addColour (.74, Colour (0xb3d291ff));
            g.setGradientFill (glint);
            g.fillEllipse (x - 17.f, y - 31.f, 30.f, 30.f);
            g.setGradientFill (ColourGradient (Colour (0xff12041b), 0.f, -30.f * openness,
                                               Colour (0x00381143), 0.f, -17.f * openness, false));
            g.fillPath (aperture);
        }

        g.addTransform (blink);
        Path lids;
        lids.startNewSubPath (-120.f, -18.f);
        lids.cubicTo (-74.f, -25.f, -40.f, -47.f, 0.f, -47.f);
        lids.cubicTo (40.f, -47.f, 74.f, -25.f, 120.f, -18.f);
        lids.lineTo (91.f, -6.f);
        lids.quadraticTo (0.f, -52.f, -91.f, -6.f);
        lids.closeSubPath();
        lids.startNewSubPath (-112.f, 7.f);
        lids.lineTo (-78.f, -3.f);
        lids.quadraticTo (0.f, 67.f, 78.f, -3.f);
        lids.lineTo (112.f, 7.f);
        lids.cubicTo (67.f, 17.f, 39.f, 47.f, 0.f, 47.f);
        lids.cubicTo (-39.f, 47.f, -67.f, 17.f, -112.f, 7.f);
        lids.closeSubPath();
        ColourGradient shell (Colour (0xff730544), -119.f, 0.f, Colour (0xff84d7ff), 119.f, 0.f, false);
        shell.addColour (.14, Colour (0xff330622));
        shell.addColour (.27, Colour (0xff7f004b));
        shell.addColour (.37, Colour (0xffff009f));
        shell.addColour (.50, Colour (0xffdf00d8));
        shell.addColour (.65, Colour (0xff9404c4));
        shell.addColour (.76, Colour (0xff6420ce));
        shell.addColour (.9, Colour (0xff382775));
        g.setGradientFill (shell);
        g.fillPath (lids);
        if (! mini)
        {
            Graphics::ScopedSaveState facets (g);
            g.reduceClipRegion (lids);
            g.setGradientFill (ColourGradient (Colour (0xbfffeaff), 0.f, -49.f,
                                               Colour (0x00ffcefa), 0.f, -30.f, false));
            g.fillPath (lids);
            auto triangle = [&] (float a, float b, float c, float d, float e, float f)
            {
                Path p;
                p.addTriangle (a, b, c, d, e, f);
                g.fillPath (p);
            };
            for (float side : { -1.f, 1.f })
            {
                g.setColour (Colour (0x55ffe0ff));
                triangle (side * 27.f, -46.f, side * 92.f, -5.f, side * 54.f, -24.f);
                triangle (side * 95.f, 6.f, side * 30.f, 45.f, side * 66.f, 17.f);
                triangle (side * 80.f, -3.f, side * 87.f, 7.f, side * 112.f, 7.f);
                g.setColour (Colour (0x66130741));
                triangle (side * 30.f, 29.f, 0.f, 43.f, side * 55.f, 23.f);
                triangle (side * 92.f, -4.f, side * 35.f, -33.f, side * 120.f, -17.f);
                triangle (side * 86.f, 1.f, side * 31.f, 47.f, side * 84.f, 11.f);
                g.setColour (Colour (0x7fffffff));
                g.drawLine (0.f, -34.f, side * 91.f, -6.f, 1.f);
                g.drawLine (side * 74.f, -2.f, side * 96.f, 8.f, 1.1f);
                g.drawLine (side * 40.f, 25.f, side * 28.f, 45.f, 1.1f);
            }
            g.drawLine (0.f, 33.f, 0.f, 47.f, 1.1f);
            hologram::glow (g, -18.f, -46.f, 24.f, Colour (0xaaffecff));
            hologram::glow (g, 90.f, -8.f, 30.f, Colour (0x9980cfff));
        }
        ColourGradient rim (Colour (0xffff6db7), -108.f, 0.f, Colour (0xff90e5ff), 112.f, 0.f, false);
        rim.addColour (.3, Colour (0xffff329a));
        rim.addColour (.55, Colour (0xffff95fa));
        rim.addColour (.8, Colour (0xffbe6fff));
        if (! mini)
        {
            g.setColour (Colour (0x28e958ff));
            g.strokePath (lids, PathStrokeType (5.f, PathStrokeType::curved));
        }
        g.setGradientFill (rim);
        g.strokePath (lids, PathStrokeType (mini ? 5.f : 1.35f, PathStrokeType::curved));
    }
}
