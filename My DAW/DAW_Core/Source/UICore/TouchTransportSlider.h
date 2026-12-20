#pragma once
#include <JuceHeader.h>
#include <optional>
#include "TouchIntent.h"

namespace DAW
{
// Absolute tap on the rail. A drag starting on the thumb keeps the offset
// between the finger and the thumb, so picking it up cannot jump the song.
class TouchTransportSlider final : public juce::Slider
{
public:
    TouchTransportSlider() : Slider(LinearHorizontal, NoTextBox) {}
    ~TouchTransportSlider() override { gesture.reset(); }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch()) { cancelTouch(); return Slider::mouseDown(e); }
        if (!isEnabled()) return;
        if (intent.owns(e.source.getIndex())) cancelTouch();
        if (!intent.begin(e.source.getIndex())) { gesture.reset(); return; }
        start = localPointToGlobal(e.position);
        origin = e.position.x;
        const float delta = getPositionOfValue(getValue()) - origin;
        grabbed = std::abs(delta) <= juce::jmin(16.f, .1f * getWidth());
        offset = grabbed ? delta : 0.f;
        previousIgnore = getViewportIgnoreDragFlag();
        setViewportIgnoreDragFlag(true);
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch()) return Slider::mouseDrag(e);
        update(e,false);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch()) return Slider::mouseUp(e);
        if (!intent.owns(e.source.getIndex())) return;
        juce::Component::SafePointer<TouchTransportSlider> self(this);
        update(e,true);
        if (self) self->cancelTouch();
    }
    void cancelTouch()
    {
        if (intent.phase == TouchIntent::Phase::idle) return;
        intent.clear();
        setViewportIgnoreDragFlag(previousIgnore);
        gesture.reset();
    }
    void visibilityChanged() override
    {
        if (!isShowing()) cancelTouch();
        Slider::visibilityChanged();
    }
    void enablementChanged() override
    {
        if (!isEnabled()) cancelTouch();
        Slider::enablementChanged();
    }
    void resized() override
    {
        cancelTouch();
        Slider::resized();
    }
private:
    void update(const juce::MouseEvent& e, bool lift)
    {
        const int id = e.source.getIndex();
        if (!intent.owns(id) || !isEnabled()) return;
        const auto delta = localPointToGlobal(e.position) - start;
        const auto phase = intent.direction(id, delta.x, delta.y);
        using P = TouchIntent::Phase;
        if (phase == P::vertical || phase == P::cancelled)
        {
            setViewportIgnoreDragFlag(false);
            return;
        }
        const bool tap = phase == P::pending && lift && !grabbed && delta.getDistanceFromOrigin() <= 8.f;
        if (!tap && phase != P::horizontal) return;
        const float lo = getPositionOfValue(getMinimum());
        const float hi = getPositionOfValue(getMaximum());
        if (!(hi > lo)) return;
        // A stationary tap uses the down position even when lift jitters.
        const float px = origin + (tap ? 0.f : delta.x + offset);
        const auto value = proportionOfLengthToValue(juce::jlimit(0.f,1.f,(px-lo)/(hi-lo)));
        if (value == getValue()) return;
        if (!gesture) gesture.emplace(*this);
        setValue(value, juce::sendNotificationSync);
    }
    TouchIntent intent;
    juce::Point<float> start;
    float origin = 0.f, offset = 0.f;
    bool grabbed = false, previousIgnore = false;
    std::optional<juce::Slider::ScopedDragNotification> gesture;
};
}
