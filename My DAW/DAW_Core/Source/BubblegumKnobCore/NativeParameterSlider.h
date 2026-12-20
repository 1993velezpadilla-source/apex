#pragma once
#include <JuceHeader.h>
#include "TouchParameterMotion.h"
#include <optional>

namespace DAW
{
// Shared by APEX's single-value instrument controls. Keep JUCE's normal
// mouse, pen, text entry, attachments, automation callbacks and reset path.
class NativeParameterSlider final : public juce::Slider
{
public:
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (owner_ || !isEnabled()) return;
        owner_ = e.source;
        if (!e.source.isTouch()) return juce::Slider::mouseDown(e);
        const auto point = e.getScreenPosition().toFloat();
        using Axis = TouchParameterMotion::Axis;
        auto axis = Axis::vertical;
        switch (getSliderStyle())
        {
            case RotaryHorizontalVerticalDrag: axis = Axis::either; break;
            case RotaryHorizontalDrag:
            case LinearHorizontal: axis = Axis::horizontal; break;
            default: break;
        }
        motion_.start(point.x,point.y,axis);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!owns(e)) return;
        if (!e.source.isTouch()) return juce::Slider::mouseDrag(e);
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
        if (e.source.isTouch()) gesture_.reset();
        else juce::Slider::mouseUp(e);
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (owner_ && !owns(e)) return;
        if (e.source.isTouch() && (gesture_ || motion_.active())) return;
        juce::Slider::mouseDoubleClick(e);
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (!owner_ || !owner_->isTouch()) juce::Slider::mouseWheelMove(e,wheel);
    }

    // Must be called before editor-owned listeners and attachments go away.
    void finishTouch()
    {
        if (owner_ && owner_->isTouch()) owner_.reset();
        gesture_.reset();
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
    double position_ = 0.;
};
}
