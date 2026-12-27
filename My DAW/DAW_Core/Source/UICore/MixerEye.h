#pragma once
#include "GraphicsQuality.h"
#include <juce_graphics/juce_graphics.h>

namespace DAW::hardware
{
// The APEX emblem uses a 500 x 250 design grid. Only the lids travel during
// a blink. The iris and pupil stay registered behind the moving aperture.
inline void apexEye(juce::Graphics& g, Box area, float openness)
{
    if (area.isEmpty()) return;
    using Colour = juce::Colour;
    using Gradient = juce::ColourGradient;
    using State = juce::Graphics::ScopedSaveState;
    const State save(g);
    const float scale = juce::jmin(area.getWidth() / 500.f, area.getHeight() / 250.f);
    g.addTransform(juce::AffineTransform::scale(scale).translated(
        area.getCentreX() - 250.f * scale, area.getCentreY() - 125.f * scale));

    const float close = juce::jlimit(0.f, 1.f, (1.f - openness) / .91f);
    const float sweep = 72.f * close;
    const float bottom = 224.f - 19.f * close;
    const float corner = 82.f + 77.f * close;
    const auto lowerLid = [bottom](juce::Path& p)
    {
        p.cubicTo(85, 136, 139, bottom, 250, bottom);
        p.cubicTo(361, bottom, 415, 136, 497, 127);
    };

    const auto aperture = [&](juce::Path& opening)
    {
        opening.startNewSubPath(3, 127);
        lowerLid(opening);
        opening.quadraticTo(451, 117 + sweep * .25f, 397, corner);
        opening.lineTo(250, 130 + sweep);
        opening.lineTo(103, corner);
        opening.quadraticTo(49, 117 + sweep * .25f, 3, 127);
        opening.closeSubPath();
    };

    if constexpr (liteHardware)
    {
        // The iris, pupil, lid travel and bypass silhouette use the same grid
        // as the metal eye, without the lens, fibres and reflected highlights.
        if (close < .995f)
        {
            const State socket(g);
            juce::Path opening;
            aperture(opening);
            g.reduceClipRegion(opening);
            g.setColour(Colour(0xffff4788));
            g.fillRect(0.f, 0.f, 250.f, 250.f);
            g.setColour(Colour(0xff994bff));
            g.fillRect(250.f, 0.f, 250.f, 250.f);
            juce::Path pupil;
            pupil.startNewSubPath(214, 114);
            pupil.cubicTo(210, 147, 226, 201, 250, 225);
            pupil.cubicTo(274, 201, 290, 147, 286, 114);
            pupil.closeSubPath();
            g.setColour(Colour(0xff05010b));
            g.fillPath(pupil);
        }
        juce::Path lid;
        lid.startNewSubPath(3, 127);
        lowerLid(lid);
        lid.cubicTo(450, 139, 357, bottom + 22, 250, bottom + 24);
        lid.cubicTo(143, bottom + 22, 50, 139, 3, 127);
        lid.closeSubPath();
        lid.addQuadrilateral(17, 6 + sweep, 250, 77 + sweep, 250, 130 + sweep, 50, 56 + sweep);
        lid.addQuadrilateral(250, 77 + sweep, 483, 6 + sweep, 450, 56 + sweep, 250, 130 + sweep);
        g.setColour(Colour(0xffe1e5ee));
        g.fillPath(lid);
        return;
    }

    if (close < .995f)
    {
        const State socket(g);
        juce::Path opening;
        aperture(opening);
        g.reduceClipRegion(opening);

        static const auto iris = []
        {
            Gradient c(Colour(0xff09050e), 0, 0, Colour(0xff0b0510), 500, 0, false);
            c.addColour(.215, Colour(0xff2c0927));
            c.addColour(.270, Colour(0xffcd0072));
            c.addColour(.345, Colour(0xffff009d));
            c.addColour(.430, Colour(0xffff039d));
            c.addColour(.500, Colour(0xff610267));
            c.addColour(.565, Colour(0xff6200ed));
            c.addColour(.660, Colour(0xff9516ff));
            c.addColour(.730, Colour(0xff6200e8));
            c.addColour(.785, Colour(0xff1b092f));
            return c;
        }();
        g.setGradientFill(iris);
        g.fillRect(0.f, 0.f, 500.f, 250.f);

        // Tapered fibres are shared by all channels. Keep sub-pixel detail
        // off small strips to avoid shimmer while the mixer is resized.
        if (scale >= .15f && graphics::quality() != graphics::Quality::Low)
        {
            static const auto fibres = []
            {
                juce::Path rays;
                for (int i = 0; i < 82; ++i)
                {
                    const float a = -.32f + .047f * i + .013f * std::sin(18.7f * i);
                    const float x = std::cos(a), y = std::sin(a);
                    const float r = 85.f + (i * 17 % 48);
                    const float start = 15.f + (i * 13 % 49);
                    const float k = 1.f + .22f * (i % 6);
                    const float bend = 4.f * std::sin(i * 2.3f);
                    rays.startNewSubPath(250 + x * start, 126 + y * start);
                    rays.lineTo(250 + x * 73 - bend * y, 126 + y * 73 + bend * x);
                    rays.lineTo(250 + x * r - k * y, 126 + y * r + k * x);
                    rays.lineTo(250 + x * r + k * y, 126 + y * r - k * x);
                    rays.closeSubPath();
                }
                return rays;
            }();
            g.setColour(Colour(0x3affe0fa));
            g.fillPath(fibres);
        }
        static const auto lens = []
        {
            Gradient c(Colour(0x94050010), 250, 137, Colour(0xb4070010), 391, 137, true);
            c.addColour(.38, Colour(0x0020002c));
            c.addColour(.74, Colour(0x2dffacec));
            c.addColour(.91, Colour(0x1303000b));
            return c;
        }();
        g.setGradientFill(lens);
        g.fillRect(0.f, 0.f, 500.f, 250.f);

        juce::Path pupil;
        pupil.startNewSubPath(214, 114);
        pupil.cubicTo(210, 147, 226, 201, 250, 225);
        pupil.cubicTo(274, 201, 290, 147, 286, 114);
        pupil.closeSubPath();
        g.setColour(Colour(0xff05010b));
        g.fillPath(pupil);
        g.setGradientFill(Gradient(Colour(0xce03000b), 250, 80 + sweep,
                                   Colour(0x0003000b), 250, 161 + sweep, false));
        g.fillRect(0.f, 0.f, 500.f, 250.f);
    }

    static const auto glint = []
    {
        Gradient c(Colour(0xff73707c), 0, 0, Colour(0xff888391), 500, 0, false);
        c.addColour(.09, Colour(0xfff9d6ef));
        c.addColour(.23, Colour(0xff271e2c));
        c.addColour(.43, Colour(0xfff2d5ea));
        c.addColour(.51, Colour(0xff88718b));
        c.addColour(.57, Colour(0xffefd5ed));
        c.addColour(.77, Colour(0xff49334c));
        c.addColour(.91, Colour(0xfff9deff));
        return c;
    }();
    juce::Path rim;
    rim.startNewSubPath(3, 127);
    lowerLid(rim);
    rim.cubicTo(450, 139, 357, bottom + 22, 250, bottom + 24);
    rim.cubicTo(143, bottom + 22, 50, 139, 3, 127);
    rim.closeSubPath();
    g.setGradientFill(glint);
    g.fillPath(rim);
    juce::Path liner;
    liner.startNewSubPath(3, 127);
    liner.cubicTo(68, 139, 141, bottom + 10, 250, bottom + 10);
    liner.cubicTo(359, bottom + 10, 432, 139, 497, 127);
    liner.cubicTo(450, 139, 357, bottom + 22, 250, bottom + 24);
    liner.cubicTo(143, bottom + 22, 50, 139, 3, 127);
    liner.closeSubPath();
    g.setColour(Colour(0x9e120b1c));
    g.fillPath(liner);
    juce::Path edge;
    edge.startNewSubPath(3, 127);
    lowerLid(edge);
    g.setColour(Colour(0xbfffc2ef));
    g.strokePath(edge, juce::PathStrokeType(3.6f));

    // Two mirrored facets meet in a chisel point over the pupil.
    static const auto chrome = []
    {
        Gradient c(Colour(0xff393440), 17, 0, Colour(0xff85818d), 250, 0, false);
        c.addColour(.09, Colour(0xffffffff));
        c.addColour(.16, Colour(0xffbab3c4));
        c.addColour(.37, Colour(0xff100d18));
        c.addColour(.54, Colour(0xff393740));
        c.addColour(.78, Colour(0xffffffff));
        c.addColour(.85, Colour(0xffd7d5dc));
        return c;
    }();
    for (bool right : {false, true})
    {
        const State wing(g);
        if (right) g.addTransform(juce::AffineTransform(-1.f, 0.f, 500.f, 0.f, 1.f, 0.f));
        juce::Path spur;
        spur.startNewSubPath(1, 127);
        spur.quadraticTo(43, 111 + .25f * sweep, 119, corner - 10);
        spur.quadraticTo(47, 129 + .25f * sweep, 1, 127);
        spur.closeSubPath();
        g.setGradientFill(glint);
        g.fillPath(spur);
        g.setColour(Colour(0xffdecde2));
        g.drawLine(1, 127, 52, 114 + .27f * sweep, 2.5f);

        g.addTransform(juce::AffineTransform::translation(0.f, sweep));
        juce::Path blade;
        blade.addQuadrilateral(17, 6, 251, 77, 251, 139, 50, 56);
        g.setGradientFill(Gradient(Colour(0xff08050c), 140, 0,
                                   Colour(0xff393342), 245, 0, false));
        g.fillPath(blade);
        juce::Path face;
        face.addQuadrilateral(17, 6, 250, 77, 250, 112, 96, 62);
        g.setGradientFill(chrome);
        g.fillPath(face);
        juce::Path tip;
        tip.addTriangle(17, 6, 96, 62, 50, 56);
        g.setGradientFill(Gradient(Colour(0xffb3a6b9), 17, 6,
                                   Colour(0xff231e28), 50, 56, false));
        g.fillPath(tip);
        g.setColour(Colour(0xcaf7e9ff));
        g.drawLine(96, 62, 250, 112, 3.0f);
        g.setColour(Colour(0x80f7edff));
        g.drawLine(17, 6, 250, 77, 2.f);
    }
}
}
