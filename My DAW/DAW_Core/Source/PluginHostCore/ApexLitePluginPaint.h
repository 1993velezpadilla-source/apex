#pragma once

#if defined(APEX_LITE) && APEX_LITE
#include "../UICore/ApexLitePaint.h"
#include <cmath>

namespace APEX::LitePluginPaint
{
using ::DAW::lite::panel;
using ::DAW::lite::control;
using ::DAW::lite::edge;
using ::DAW::lite::ink;
using ::DAW::lite::rose;
using ::DAW::lite::canvas;

inline void plate (juce::Graphics& g, juce::Rectangle<float> bounds,
                   juce::Colour fill = panel, juce::Colour outline = edge)
{
    if (bounds.isEmpty()) return;
    g.setColour (fill);
    g.fillRect (bounds);
    g.setColour (outline);
    g.drawRect (bounds, 1.f);
}

// Editors supply their own range, normalised position, zero and accent.
// Draw the value once, leaving the middle free for numeric or pitch feedback.
inline void dial (juce::Graphics& g, float cx, float cy, float radius,
                  float start, float end, float position, juce::Colour accent,
                  float zero = 0.f)
{
    if (radius <= 0.f) return;
    const auto face = juce::Rectangle<float> (2 * radius, 2 * radius).withCentre ({ cx, cy });
    g.setColour (control);
    g.fillEllipse (face);
    g.setColour (edge);
    g.drawEllipse (face, 1.f);
    const auto angle = start + (end - start) * position;
    const auto origin = start + (end - start) * zero;
    if (std::abs (angle - origin) > .001f)
    {
        juce::Path arc;
        arc.addCentredArc (cx, cy, radius, radius, 0.f,
                           juce::jmin (angle, origin), juce::jmax (angle, origin), true);
        g.setColour (accent);
        g.strokePath (arc, juce::PathStrokeType (juce::jlimit (1.5f, 3.f, radius * .11f)));
    }

    const float dx = radius * std::sin (angle), dy = -radius * std::cos (angle);
    g.setColour (ink);
    g.drawLine (cx + dx * .75f, cy + dy * .75f, cx + dx * .98f, cy + dy * .98f, 2.f);
}
}
#endif
