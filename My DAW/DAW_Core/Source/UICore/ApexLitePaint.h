#pragma once
#include <juce_graphics/juce_graphics.h>

namespace DAW::lite
{
    // Paint only. Callers retain all hit tests and responsive layout decisions.
    inline const juce::Colour canvas {0xff0f1118}, panel {0xff15171e}, control {0xff252833},
                              edge {0xff424755}, hot {0xff333849}, selected {0xff472438},
                              rose {0xffff4788}, mint {0xff61eacb}, ink {0xfff6f7ff};

    inline void button(juce::Graphics& g, juce::Rectangle<float> b, bool on, bool hover)
    {
        if (b.isEmpty() || !g.clipRegionIntersects(b.getSmallestIntegerContainer())) return;
        g.setColour(on ? selected : hover ? hot : control);
        g.fillRoundedRectangle(b, 4.f);
        g.setColour(on ? rose : hover ? mint : edge);
        g.drawRoundedRectangle(b.reduced(.5f), 4.f, 1.f);
    }

    inline void eye(juce::Graphics& g, juce::Rectangle<float> b, juce::Point<float> gaze = {})
    {
        if (b.isEmpty()) return;
        juce::Graphics::ScopedSaveState state(g);
        const auto c = b.getCentre();
        const auto r = juce::jmin(b.getWidth() * .155f, b.getHeight() * .36f);
        juce::Path lid;
        lid.startNewSubPath(b.getX(), c.y);
        lid.quadraticTo(c.x, c.y - b.getHeight(), b.getRight(), c.y);
        lid.quadraticTo(c.x, c.y + b.getHeight(), b.getX(), c.y);
        lid.closeSubPath();
        g.setColour(ink);
        g.strokePath(lid, juce::PathStrokeType(juce::jmax(1.f, b.getWidth() * .038f)));
        const auto pupil = c + juce::Point<float>(juce::jlimit(-r,r,gaze.x), juce::jlimit(-r*.24f,r*.24f,gaze.y));
        g.setColour(rose);
        g.fillEllipse(pupil.x-r, pupil.y-r, r*2.f, r*2.f);
        g.setColour(canvas);
        g.fillEllipse(pupil.x-r*.48f, pupil.y-r*.48f, r*.96f, r*.96f);
    }
}
