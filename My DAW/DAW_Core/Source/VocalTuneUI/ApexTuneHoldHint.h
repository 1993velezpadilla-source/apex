#pragma once

#include <JuceHeader.h>

namespace apex { namespace vocaltune {

// A hint lives with its control. The top-level component only hosts its paint
// surface, so switching takes or destroying a popover cannot orphan a bubble.
class TuneHoldHint final : public juce::Component, private juce::Timer
{
public:
    TuneHoldHint() { setInterceptsMouseClicks(false,false); setVisible(false); }
    ~TuneHoldHint() override { cancel(); }

    void begin(juce::Component& owner, const juce::MouseEvent& e, const juce::String& text)
    {
        cancel();
        if (!e.source.isTouch() || text.isEmpty() || !owner.isEnabled()) return;
        target = &owner;
        finger = e.source.getIndex();
        message = text;
        origin = e.getScreenPosition();
        startTimer(540);
    }

    void drag(const juce::MouseEvent& e)
    {
        if (e.source.getIndex() == finger && e.getDistanceFromDragStart() > 8) cancel();
    }

    bool finish(const juce::MouseEvent& e)
    {
        if (e.source.getIndex() != finger) return false;
        const bool tap = target != nullptr && !isVisible() && e.getDistanceFromDragStart() <= 8;
        cancel();
        return tap;
    }

    void cancel()
    {
        stopTimer();
        setVisible(false);
        if (auto* parent = getParentComponent()) parent->removeChildComponent(this);
        target = nullptr;
        finger = -1;
    }

private:
    juce::Component::SafePointer<juce::Component> target;
    juce::Point<int> origin;
    juce::String message;
    int finger = -1;

    void timerCallback() override
    {
        if (!target || !target->isShowing() || !target->isEnabled()
            || !target->isMouseButtonDown(true)) { cancel(); return; }
        if (isVisible()) return;
        auto* host = target->getTopLevelComponent();
        const auto safe = host->getLocalBounds().reduced(6);
        const int width = juce::jmin(292,safe.getWidth());
        if (width < 130 || safe.getHeight() < 60) { cancel(); return; }
        const auto point = host->getLocalPoint(nullptr, origin);
        const auto anchor = host->getLocalArea(target.getComponent(),target->getLocalBounds());
        const int y = anchor.getY() >= 92 ? anchor.getY()-86 : anchor.getBottom()+12;
        setBounds(juce::Rectangle<int>(point.x-width/2,y,width,60).constrainedWithin(safe));
        host->addAndMakeVisible(this);
        toFront(false);
        startTimer(100);
    }

    void paint(juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced(1.f);
        g.setColour(juce::Colour(0xfe201e32)); g.fillRoundedRectangle(r,10);
        g.setColour(juce::Colour(0xffa882ab)); g.drawRoundedRectangle(r,10,1);
        g.setColour(juce::Colour(0xfffcf4ff));
        g.setFont(juce::FontOptions(13.5f));
        g.drawFittedText(message,getLocalBounds().reduced(11,4),juce::Justification::centredLeft,3);
    }
};

// Normal desktop clicks and keyboard activation remain native JUCE actions.
// A touch is committed only on release, before which it can become a hint.
class TuneHintButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
private:
    TuneHoldHint hint;
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || getTooltip().isEmpty()) { juce::TextButton::mouseDown(e); return; }
        hint.begin(*this,e,getTooltip());
        setState(buttonDown);
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || getTooltip().isEmpty()) { juce::TextButton::mouseDrag(e); return; }
        hint.drag(e);
        if (e.getDistanceFromDragStart()>8) setState(buttonNormal);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || getTooltip().isEmpty()) { juce::TextButton::mouseUp(e); return; }
        const bool tap = hint.finish(e) && isEnabled() && getLocalBounds().contains(e.getPosition());
        setState(buttonNormal);
        if (tap) triggerClick();
    }
};

}} // namespace apex::vocaltune
