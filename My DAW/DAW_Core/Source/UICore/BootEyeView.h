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
        const float blink = juce::jlimit(0.f, 1.f, std::abs(age - 820.f) / 155.f);
        const float open = bootEyeOpening(age / 1000.f) * blink;
        juce::Path eye;
        eye.startNewSubPath(213, 304);
        auto cubic = [&](float, float, float a, float b, float c, float d, float x, float y)
            { eye.cubicTo(a, b, c, d, x, y); };
        upperBootLid(open, cubic);
        lowerBootLid(open, cubic);
        eye.closeSubPath();
        const float scale = juce::jmin(getWidth() * 0.72f / 774.f, getHeight() / 600.f, 0.72f);
        const auto centre = getLocalBounds().getCentre().toFloat();
        const auto placement = juce::AffineTransform::translation(-600.f,-337.f).scaled(scale)
            .translated(centre.x, centre.y);
        eye.applyTransform(placement);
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
            for (int i = 0; i < 48; ++i)
            {
                const float angle = i * juce::MathConstants<float>::twoPi / 48.f;
                const juce::Point<float> spoke(std::cos(angle) * r, std::sin(angle) * r);
                g.setColour(i % 3 ? juce::Colour(0xffdb599a) : juce::Colour(0xfff8afd8));
                g.drawLine({centre + spoke * .49f, centre + spoke * .94f}, scale * 2);
            }
            g.setColour(juce::Colour(0xff130d22));
            g.fillEllipse(centre.x-r*.29f,centre.y-r*.82f,r*.58f,r*1.64f);
        }
        g.setColour(juce::Colour(0xffd4a2d4));
        g.strokePath(eye, juce::PathStrokeType(juce::jmax(1.f, scale*4.f)));
        // Same outer silhouette as the sculpted Win32 brow plates.
        for (bool right : {false, true})
        {
            juce::Path brow;
            brow.startNewSubPath(91,136);
            brow.cubicTo(211,139,464,191,585,237);
            brow.lineTo(570,257);
            brow.cubicTo(439,225,278,190,172,210);
            brow.cubicTo(131,208,106,179,91,136);
            brow.closeSubPath();
            if (right) brow.applyTransform(juce::AffineTransform(-1,0,1200,0,1,0));
            brow.applyTransform(juce::AffineTransform::translation(0,16*open).followedBy(placement));
            const auto bounds = brow.getBounds();
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xffb3a8bf), bounds.getTopLeft(),
                juce::Colour(0xff221529), bounds.getBottomLeft(), false));
            g.fillPath(brow);
            g.setColour(juce::Colour(0xffdb4c96));
            g.strokePath(brow, juce::PathStrokeType(1.f));
        }
        const int baseline = juce::roundToInt(centre.y + 130.f * scale);
        g.setColour(juce::Colour(0xfff6e1f2));
        g.setFont(juce::Font(juce::FontOptions(26.f, juce::Font::bold | juce::Font::italic)).withExtraKerningFactor(.15f));
        g.drawText("APEX",0,baseline,getWidth(),34,juce::Justification::centred);
        g.setColour(juce::Colour(0xffc89cbe));
        g.setFont(juce::Font(juce::FontOptions(12.f)));
        g.drawText("Powered by Bubblegum Engine",0,baseline+33,getWidth(),20,juce::Justification::centred);
    }
private:
    void timerCallback() override
    {
        repaint();
        if (juce::Time::getMillisecondCounterHiRes() - started > 1420) stopTimer();
    }
    const double started = juce::Time::getMillisecondCounterHiRes();
};
}
