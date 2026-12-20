#pragma once

#include "TouchGlide.h"

namespace DAW::UI
{
// Rows travel under the finger during a swipe. A control can therefore still be
// "down" on release after travelling hundreds of pixels. Measure in the fixed
// viewport, and let only a stationary tap on the original control take action.
class PickerTouch final : private juce::MouseListener
{
public:
    explicit PickerTouch(juce::Viewport& viewport)
        : view(viewport), glide(viewport, [this](double now) {
            scroll(juce::roundToInt(glide.y.advance(view.getViewPositionY(), 0, limit(), now)));
        })
    {
        // This list owns its fling, including tap-to-brake. Never run the
        // default drag animator and the APEX one on the same viewport.
        view.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
        view.addMouseListener(this, true);
    }

    ~PickerTouch() override { view.removeMouseListener(this); }

    void cancel()
    {
        source = -1;
        target = nullptr;
        glide.stop();
    }

    bool accepts(const juce::MouseEvent& e) const
    {
        if (!e.source.isTouch()) return true;
        return matches(e) && !moved && !braking
            && e.getEventRelativeTo(&view).position.getDistanceFrom(start) < slop
            && view.getViewPositionY() == firstY;
    }

    // JUCE's ListBox may reveal a recycled row before listBoxItemClicked.
    void restoreAfterSuppressedClick(const juce::MouseEvent& e)
    {
        if (matches(e)) scroll(lastY);
    }

private:
    bool matches(const juce::MouseEvent& e) const
    {
        return e.source.isTouch() && e.source.getIndex() == source
            && target.getComponent() == e.originalComponent
            && juce::Desktop::getInstance().getNumDraggingMouseSources() <= 1;
    }

    int limit() const
    {
        auto* content = view.getViewedComponent();
        return content ? juce::jmax(0, content->getHeight() - view.getMaximumVisibleHeight()) : 0;
    }

    void scroll(int y) { view.setViewPosition(view.getViewPositionX(), y); }

    void mouseDown(const juce::MouseEvent& e) override
    {
        braking = glide.y.active();
        cancel();
        if (!e.source.isTouch() || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1) return;
        auto* content = view.getViewedComponent();
        if (!content || !(content == e.originalComponent || content->isParentOf(e.originalComponent))) return;
        for (auto* c = e.originalComponent; c != nullptr && c != &view; c = c->getParentComponent())
            if (c->getViewportIgnoreDragFlag() || dynamic_cast<juce::Slider*>(c)) return;
        target = e.originalComponent;
        source = e.source.getIndex();
        start = e.getEventRelativeTo(&view).position;
        firstY = lastY = view.getViewPositionY();
        moved = false;
        glide.y.begin(firstY, TouchGlide::now());
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!matches(e)) return cancel();
        auto delta = e.getEventRelativeTo(&view).position - start;
        moved = moved || delta.getDistanceFromOrigin() >= slop;
        if (!moved) return;
        lastY = juce::jlimit(0, limit(), firstY - juce::roundToInt(delta.y));
        scroll(lastY);
        glide.y.sample(lastY, TouchGlide::now());
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!matches(e) || !moved) return cancel();
        source = -1;
        target = nullptr;
        glide.release();
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override { cancel(); }

    juce::Viewport& view;
    TouchGlide glide;
    juce::Component::SafePointer<juce::Component> target;
    juce::Point<float> start;
    int source = -1, firstY = 0, lastY = 0;
    bool moved = false, braking = false;
    static constexpr float slop = 8.f;
};

class PickerViewport final : public juce::Viewport
{
public:
    PickerTouch touch { *this };
};

template <class Base>
class PickerControl : public Base
{
public:
    using Base::Base;
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.source.isTouch())
            if (auto* view = this->template findParentComponentOfClass<PickerViewport>())
                if (!view->touch.accepts(e) || !this->getLocalBounds().toFloat().contains(e.position))
                {
                    this->setState(juce::Button::buttonNormal);
                    return;
                }
        Base::mouseUp(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (e.source.isTouch())
            if (auto* view = this->template findParentComponentOfClass<PickerViewport>())
                if (!view->touch.accepts(e))
                {
                    this->setState(juce::Button::buttonNormal);
                    return;
                }
        Base::mouseDrag(e);
    }
};

using PickerButton = PickerControl<juce::Button>;
}
