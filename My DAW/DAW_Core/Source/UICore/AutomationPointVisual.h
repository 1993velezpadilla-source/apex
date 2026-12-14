#pragma once
#include <JuceHeader.h>

namespace DAW
{
inline void drawAutomationPoint(juce::Graphics& g, float x, float y,
                                juce::Colour colour, bool selected = false)
{
    const float radius = selected ? 6.5f : 5.f;
    const juce::Rectangle<float> dot(x - radius, y - radius, 2.f * radius, 2.f * radius);
    g.setColour(juce::Colours::black.withAlpha(0.85f));
    g.fillEllipse(dot.expanded(1.f));
    g.setColour(colour);
    g.fillEllipse(dot);
    if (selected)
    {
        g.setColour(juce::Colours::white);
        g.drawEllipse(dot, 1.4f);
    }
}
}
