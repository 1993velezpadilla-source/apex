#pragma once
#include <JuceHeader.h>
#include "../BootEyeContour.h"

namespace DAW {
class BootEyeView : public juce::Component, private juce::Timer
{
public:
    BootEyeView()
    {
        setOpaque(true);
        setInterceptsMouseClicks(false, false);
        startTimerHz(30);
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff0c0a14));
        const float age = float(juce::Time::getMillisecondCounterHiRes() - started);
        const float t = juce::jlimit(0.f, 1.f, age / 430.f);
        const float open = 0.15f + 0.85f * t * (2.f - t);
        juce::Path eye;
        eye.startNewSubPath(213, 304);
        auto cubic = [&](float, float, float a, float b, float c, float d, float x, float y)
            { eye.cubicTo(a, b, c, d, x, y); };
        upperBootLid(open, cubic);
        lowerBootLid(open, cubic);
        eye.closeSubPath();
        const float scale = juce::jmin(getWidth() * 0.72f / 774.f, getHeight() / 600.f, 0.72f);
        const auto centre = getLocalBounds().getCentre().toFloat();
        eye.applyTransform(juce::AffineTransform::translation(-600.f,-337.f).scaled(scale)
            .translated(centre.x, centre.y));
        g.setColour(juce::Colour(0xff38203d));
        g.fillPath(eye);
        {
            juce::Graphics::ScopedSaveState saved(g);
            g.reduceClipRegion(eye);
            const float r = 85.f * scale;
            juce::ColourGradient iris(juce::Colour(0xfff59cda), centre.x, centre.y,
                juce::Colour(0xffab286a), centre.x + r, centre.y, true);
            g.setGradientFill(iris);
            g.fillEllipse(centre.x-r,centre.y-r,2*r,2*r);
            g.setColour(juce::Colour(0xff130d22));
            g.fillEllipse(centre.x-r*.29f,centre.y-r*.82f,r*.58f,r*1.64f);
        }
        g.setColour(juce::Colour(0xffd4a2d4));
        g.strokePath(eye, juce::PathStrokeType(juce::jmax(1.f, scale*4.f)));
    }
private:
    void timerCallback() override
    {
        repaint();
        if (juce::Time::getMillisecondCounterHiRes() - started > 450) stopTimer();
    }
    const double started = juce::Time::getMillisecondCounterHiRes();
};
}
