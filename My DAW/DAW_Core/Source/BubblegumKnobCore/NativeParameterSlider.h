#pragma once
#include <JuceHeader.h>
#include "DialSlider.h"
#include "TouchParameterMotion.h"
#include <optional>

namespace DAW
{
// Shared by APEX's single-value instrument controls. Keep JUCE's normal
// mouse, pen, text entry, attachments, automation callbacks and reset path.
class NativeParameterSlider final : public DialSlider
{
public:
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (owner_ || !isEnabled()) return;
        owner_ = e.source;
        // A value label that registers this slider as a listener must remain
        // editable on tap. Use relative motion there, even on desktop, so a
        // click above a linear rail cannot snap the parameter to maximum.
        relativeDrag_ = e.source.isTouch() || e.eventComponent != this;
        if (!relativeDrag_) return juce::Slider::mouseDown(e);
        const auto point = e.getScreenPosition().toFloat();
        using Axis = TouchParameterMotion::Axis;
        motion_.start(point.x, point.y, isHorizontal() ? Axis::horizontal : Axis::vertical);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!owns(e)) return;
        if (!relativeDrag_) return juce::Slider::mouseDrag(e);
        if (!isEnabled() || getMaximum() <= getMinimum()) return;
        const auto point = e.getScreenPosition().toFloat();
        const float delta = motion_.move(point.x,point.y);
        if (delta == 0.f) return;
        if (!gesture_)
        {
            juce::Component::SafePointer<NativeParameterSlider> alive(this);
            hideTextBox(true);
            if (!alive || !owns(e)) return;
            gesture_.emplace(*this);
            if (!alive || !owns(e)) return;
            position_ = valueToProportionOfLength(getValue());
        }
        // Keep sub-step motion while a parameter is snapped to its interval.
        // Clamp on each step so reversing at a limit responds immediately.
        const int extent = getSliderStyle() == LinearVertical ? getHeight()
                         : getSliderStyle() == LinearHorizontal ? getWidth()
                         : getMouseDragSensitivity();
        position_ = juce::jlimit(0.,1.,position_ + delta / double(juce::jmax(96,extent)));
        setValue(proportionOfLengthToValue(position_), juce::sendNotificationSync);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!owns(e)) return;
        owner_.reset();
        if (relativeDrag_) gesture_.reset();
        else juce::Slider::mouseUp(e);
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (owner_ && !owns(e)) return;
        if (relativeDrag_ && (gesture_ || motion_.active())) return;
        juce::Slider::mouseDoubleClick(e);
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (!owner_) DialSlider::mouseWheelMove(e,wheel);
    }

    // Must be called before editor-owned listeners and attachments go away.
    void finishTouch()
    {
        if (relativeDrag_) owner_.reset();
        gesture_.reset();
    }

    void lookAndFeelChanged() override
    {
        // A layout or orientation change can replace the captured value
        // label. End its gesture before JUCE deletes the mouse-up target.
        if (relativeDrag_ && owner_ && owner_->getComponentUnderMouse() != this)
            finishTouch();
        juce::Slider::lookAndFeelChanged();
    }

    void enablementChanged() override
    {
        juce::Slider::enablementChanged();
        if (!isEnabled()) finishTouch();
    }

    void visibilityChanged() override
    {
        if (!isShowing()) finishTouch();
    }

    void parentHierarchyChanged() override
    {
        if (!isShowing()) finishTouch();
    }

private:
    bool owns(const juce::MouseEvent& e) const { return owner_ && *owner_ == e.source; }
    TouchParameterMotion motion_;
    std::optional<juce::MouseInputSource> owner_;
    std::optional<juce::Slider::ScopedDragNotification> gesture_;
    bool relativeDrag_ = false;
    double position_ = 0.;
};
}
