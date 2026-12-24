#pragma once
#include "ApexPhoneToolsVisuals.h"
#include "ApexPointerPolicy.h"
#include "ButtonTapFeedback.h"

namespace DAW::phoneui
{
// One direct press owns both the preview and the eventual tap. The caller
// retains its existing mouse commands, shortcuts and menu callbacks.
class ToolbarPress final : private juce::Timer
{
public:
    explicit ToolbarPress(juce::Component& owner) : owner_(owner), feedback_(owner) {}

    bool begin(const juce::MouseEvent& e, juce::Rectangle<int> target,
               const juce::String& title, const juce::String& help = {})
    {
        hint_.dismiss();
        if (gesture_.down || !owner_.isEnabled() || !target.contains(e.getPosition())
            || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1)
        {
            cancel();
            return false;
        }
        source_ = e.source;
        target_ = target;
        title_ = title;
        help_ = help.isEmpty() ? toolHint(title) : help;
        gesture_.begin(e.source.getIndex());
        feedback_.press(target.toFloat());
        ripple_.begin(e, holdMs, slop);
        startTimer(holdMs);
        return true;
    }

    bool move(const juce::MouseEvent& e)
    {
        if (!gesture_.down) return false;
        gesture_.move(e.source.getIndex(), e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY());
        if (gesture_.cancelled || !source_ || *source_ != e.source || !owner_.isEnabled()
            || e.getDistanceFromDragStart() > slop || !target_.contains(e.getPosition())
            || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1)
        {
            cancel();
            return false;
        }
        return true;
    }

    bool release(const juce::MouseEvent& e)
    {
        if (!move(e)) return false;
        stopTimer();
        ripple_.cancel();
        // Slow message delivery must never turn a long press into a command.
        if (!gesture_.shown && e.getLengthOfMousePress() >= holdMs) showHint();
        const bool tapped = gesture_.release(e.source.getIndex());
        source_.reset();
        feedback_.release(tapped);
        return tapped;
    }

    void paint(juce::Graphics& g) const { feedback_.paint(g); }
    void cancel()
    {
        stopTimer();
        gesture_.reset();
        source_.reset();
        ripple_.cancel();
        feedback_.clear();
        hint_.dismiss();
    }
private:
    static constexpr int holdMs = 480, slop = 8;
    void showHint()
    {
        if (gesture_.hold())
            hint_.showFor(owner_, target_, title_, help_);
    }
    void timerCallback() override
    {
        stopTimer();
        if (!owner_.isShowing() || !owner_.isEnabled() || !source_ || !source_->isDragging()
            || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1)
            return cancel();
        showHint();
    }
    juce::Component& owner_;
    ButtonTapFeedback feedback_;
    ToolHintCard hint_;
    mobile::ToolHintGesture gesture_;
    ::apex::HoldRipple ripple_;
    std::optional<juce::MouseInputSource> source_;
    juce::Rectangle<int> target_;
    juce::String title_, help_;
};

// Real JUCE children remain the hit-test winners. Direct input dispatches
// one normal Button click, including its accessibility and toggle behavior.
class ToolbarButton : public juce::TextButton
{
public:
    explicit ToolbarButton(const juce::String& title, const juce::String& help = {})
        : juce::TextButton(title), title_(title), help_(help) {}
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!ApexPointerPolicy::isDirect(e)) return juce::TextButton::mouseDown(e);
        setState(press_.begin(e, getLocalBounds(), title_, help_) ? buttonDown : buttonNormal);
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!ApexPointerPolicy::isDirect(e)) return juce::TextButton::mouseDrag(e);
        if (!press_.move(e)) setState(buttonNormal);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!ApexPointerPolicy::isDirect(e)) return juce::TextButton::mouseUp(e);
        setState(buttonNormal);
        if (press_.release(e)) triggerClick();
    }
    void visibilityChanged() override
    {
        juce::TextButton::visibilityChanged();
        if (!isShowing()) press_.cancel();
    }
    void moved() override { press_.cancel(); }
    void resized() override { press_.cancel(); juce::TextButton::resized(); }
private:
    ToolbarPress press_{*this};
    juce::String title_, help_;
};
}
