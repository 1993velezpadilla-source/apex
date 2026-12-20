#pragma once
#include <JuceHeader.h>
#include <memory>

namespace apex
{
// UI thread only. The control owns menu dispatch. This observer never synthesises
// events or intercepts a pointer. Retain no timer or child after cancellation.
class HoldRipple final
{
    class Wave final : public juce::Component, private juce::Timer
    {
    public:
        Wave(const juce::MouseEvent& e, int ms, int slop)
            : origin(e.eventComponent), source(e.source), down(source.getLastMouseDownTime()),
              screen(e.getScreenPosition()), started(juce::Time::getMillisecondCounterHiRes()),
              duration(juce::jmax(1,ms)), radius(juce::jmax(1,slop))
        {
            setInterceptsMouseClicks(false,false);
            setAccessible(false);
            setAlwaysOnTop(true);
            setWantsKeyboardFocus(false);
            startTimer(juce::jmin(85,duration/2+1));
        }
        ~Wave() override { clear(); }
        void clear()
        {
            stopTimer();
            setVisible(false);
            if (auto* host=getParentComponent()) host->removeChildComponent(this);
        }
        void paint(juce::Graphics& g) override
        {
            const auto c=getLocalBounds().toFloat().getCentre();
            const auto ring=[c](float r) { return juce::Rectangle<float>(2*r,2*r).withCentre(c); };
            const float t=juce::jlimit(0.f,1.f,elapsed/duration);
            const float w=juce::jlimit(0.f,1.f,(elapsed-duration)/300.f);
            const auto ink=juce::Colour(t<1.f ? 0xffff65ad : 0xff66f2e0);
            const float r=23.f+8.f*t;
            const auto disk=ring(r);
            g.setColour(ink.withAlpha(.11f*t));
            g.fillEllipse(disk);
            g.setColour(juce::Colours::black.withAlpha(.41f));
            g.drawEllipse(disk,4.f);
            g.setColour(ink.withAlpha(.94f));
            if (t<1.f)
            {
                juce::Path arc;
                arc.addCentredArc(c.x,c.y,r,r,0,0,juce::MathConstants<float>::twoPi*t,true);
                g.strokePath(arc,juce::PathStrokeType(2.4f,juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
            }
            else
            {
                g.drawEllipse(disk,2.f);
                g.setColour(ink.withAlpha(.72f*(1.f-w)));
                g.drawEllipse(ring(r+18.f*w*(2.f-w)),2.5f-w);
            }
        }
    private:
        void timerCallback() override
        {
            const float now=(float)(juce::Time::getMillisecondCounterHiRes()-started);
            if (!origin || !origin->isShowing() || !origin->isEnabled()
                || !source.isDragging() || source.getLastMouseDownTime()!=down
                || juce::Desktop::getInstance().getNumDraggingMouseSources()>1
                || source.getScreenPosition().getDistanceFrom(screen.toFloat())>radius
                || now>8000.f)
            {
                clear();
                return;
            }
            auto* host=origin->getTopLevelComponent();
            if (!host || (getParentComponent() && getParentComponent()!=host))
            {
                clear();
                return;
            }
            if (!getParentComponent())
            {
                const auto centre=host->getLocalPoint(nullptr,screen);
                setBounds(juce::Rectangle<int>(104,104).withCentre(centre));
                host->addAndMakeVisible(*this);
                startTimerHz(60);
            }
            if (elapsed<duration+300.f)
            {
                elapsed=now;
                repaint();
                if (elapsed>=duration+300.f) startTimer(100);
            }
        }
        juce::Component::SafePointer<juce::Component> origin;
        juce::MouseInputSource source;
        const juce::Time down;
        const juce::Point<int> screen;
        const double started;
        const int duration, radius;
        float elapsed=0;
    };
    std::unique_ptr<Wave> wave;
public:
    void begin(const juce::MouseEvent& e, int holdMs, int slopPx)
    {
        cancel();
        if (e.source.getType()!=juce::MouseInputSource::InputSourceType::mouse && e.eventComponent && !e.mods.isPopupMenu()
            && juce::Desktop::getInstance().getNumDraggingMouseSources()<=1)
            wave=std::make_unique<Wave>(e,holdMs,slopPx);
    }
    void cancel() { wave.reset(); }
};
}
