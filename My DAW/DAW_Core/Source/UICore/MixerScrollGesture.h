#pragma once
#include "TouchGlide.h"
#include "MixerPanel.h"
#include "TrackList.h"

namespace DAW
{
// JUCE delivers deep mouse-listener events after the target component.
// Observe only swipes accepted by the existing row/strip gesture gates.
// Neither a control drag nor reorder auto-scroll can launch a fling.
class MixerScrollGesture final : public juce::MouseListener
{
public:
    explicit MixerScrollGesture(juce::Component& owner)
        : glide_(owner, [this](double time) { advance(time); }) {}

    void attach(juce::Viewport& mixer, juce::Viewport& timeline, TrackList& rows)
    {
        mixer_ = &mixer;
        timeline_ = &timeline;
        rows_ = &rows;
    }

    void cancel()
    {
        glide_.stop();
        source_ = nullptr;
        pointer_ = -1;
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const bool braking = scroll().active();
        const bool previousVertical = vertical_;
        cancel();
        if (!ApexPointerPolicy::isDirect(e) || e.mods.isPopupMenu()
            || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1) return;
        auto* c = e.originalComponent;
        if (!c) return;
        vertical_ = rows_ && rows_->isParentOf(c);
        const bool brake = braking && previousVertical == vertical_;
        if (auto* strip = dynamic_cast<MixerStrip*>(c))
        {
            if (brake) strip->brakeTouch();
        }
        else if (auto* row = dynamic_cast<TrackRow*>(c))
        {
            if (brake) row->brakeTouch();
        }
        else
        {
            auto* owner = c->findParentComponentOfClass<MixerStrip>();
            if (!owner || !owner->childNavigation(c, brake)) return;
        }
        auto* view = viewport();
        if (!view || (!vertical_ && !view->isParentOf(c))) return;
        source_ = c;
        pointer_ = e.source.getIndex();
        scroll().begin(position(*view), glide_.now());
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (pointer_ < 0 || e.source.getIndex() != pointer_) return;
        auto* view = viewport();
        if (!view || source_.getComponent() != e.originalComponent
            || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1) return cancel();
        auto* strip = dynamic_cast<MixerStrip*>(e.originalComponent);
        auto* row = dynamic_cast<TrackRow*>(e.originalComponent);
        auto* parent = e.originalComponent->findParentComponentOfClass<MixerStrip>();
        if ((strip && strip->isTouchScrolling()) || (row && row->isTouchScrolling())
            || (parent && parent->scrollFromChild(e)))
            if (auto* current = viewport()) scroll().sample(position(*current), glide_.now());
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (pointer_ < 0 || e.source.getIndex() != pointer_) return;
        pointer_ = -1;
        auto* view = viewport();
        // The Pencil follows the tip and stops precisely on lift.
        if (!ApexPointerPolicy::shouldKineticPan(e) || !view || source_.getComponent() != e.originalComponent)
            return cancel();
        size_ = view->getViewArea().withZeroOrigin();
        glide_.release();
        if (!scroll().active()) cancel();
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override { cancel(); }

private:
    KineticScroll& scroll() { return vertical_ ? glide_.y : glide_.x; }
    juce::Viewport* viewport() const { return vertical_ ? timeline_.getComponent() : mixer_.getComponent(); }
    int position(juce::Viewport& vp) const { return vertical_ ? vp.getViewPositionY() : vp.getViewPositionX(); }

    void advance(double time)
    {
        auto* view = viewport();
        auto* content = view ? view->getViewedComponent() : nullptr;
        if (!content || !source_ || !source_->isShowing() || !view->isShowing()
            || size_ != view->getViewArea().withZeroOrigin()
            || (vertical_ ? (!rows_ || !rows_->isParentOf(source_)) : !view->isParentOf(source_)))
            return cancel();
        const int maximum = vertical_ ? content->getHeight() - view->getViewHeight()
                                      : content->getWidth() - view->getViewWidth();
        const int current = position(*view);
        const int next = juce::roundToInt(scroll().advance(current, 0, juce::jmax(0, maximum), time));
        if (next != current)
        {
            if (vertical_)
            {
                // Keep the arranger and all portrait strip rows in lockstep.
                if (!rows_->onReorderAutoScroll || !rows_->onReorderAutoScroll(next - current))
                    return cancel();
            }
            else
                view->setViewPosition(next, view->getViewPositionY());
        }
    }

    juce::Component::SafePointer<juce::Viewport> mixer_, timeline_;
    juce::Component::SafePointer<TrackList> rows_;
    juce::Component::SafePointer<juce::Component> source_;
    TouchGlide glide_;
    juce::Rectangle<int> size_;
    int pointer_ = -1;
    bool vertical_ = false;
};
}
