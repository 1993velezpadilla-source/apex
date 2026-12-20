#pragma once
#include <JuceHeader.h>
#include <map>
#include "MobilePanelGeometry.h"

namespace DAW {
// Listen to channel descendants too, including the same strips reparented into portrait rows.
class MixerWidthGesture final : public juce::MouseListener
{
public:
    std::function<bool(juce::Component*)> isChannel;
    std::function<void(float)> resizeChannels;
    std::function<bool()> usesPortraitRows;
    std::function<void()> resizePortraitWidth;
    std::function<void(float, juce::Point<float>)> resizePortraitHeight;

    float portraitWidthScale() const noexcept { return portraitWidthScale_; }
    void cancel() noexcept
    {
        touches.clear();
        pinchViewport = nullptr;
        pinching = false;
    }
    bool suppressControl(const juce::MouseEvent& e) const
    {
        return e.source.isTouch() && (pinching || (touches.size() == 1
            && touches.count(e.source.getIndex()) == 0 && juce::Desktop::getInstance().getNumDraggingMouseSources() > 1));
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || !isChannel || !isChannel(e.originalComponent)) return;
        // A rotation or destroyed strip can swallow the previous mouseUp.
        if (!touches.empty() && juce::Desktop::getInstance().getNumDraggingMouseSources() == 1)
            cancel();
        if (touches.empty() && !(usesPortraitRows && usesPortraitRows()))
            pinchViewport = e.originalComponent->findParentComponentOfClass<juce::Viewport>();
        touches[e.source.getIndex()] = e.getScreenPosition().toFloat();
        if (touches.size() == 2)
            beginPinch();
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        auto it = touches.find(e.source.getIndex());
        if (!e.source.isTouch() || it == touches.end()) return;
        it->second = e.getScreenPosition().toFloat();
        if (!pinching || touches.size() != 2) return;

        const auto first = touches.begin()->second;
        const auto second = touches.rbegin()->second;
        if (portrait)
        {
            using Axis = mobile::PortraitMixerPinch::Axis;
            const auto span = second - first;
            const auto step = portraitPinch.move(span.x, span.y);
            if (step.ratio == 1.0f) return;
            if (step.axis == Axis::height && resizePortraitHeight)
                resizePortraitHeight(step.ratio, (first + second) * 0.5f);
            else if (step.axis == Axis::width)
            {
                const auto next = juce::jlimit(0.70f, 1.0f, portraitWidthScale_ * step.ratio);
                if (next == portraitWidthScale_) return;
                portraitWidthScale_ = next;
                if (resizePortraitWidth) resizePortraitWidth();
            }
            return;
        }

        if (startDistance <= 4.0f) { beginPinch(); return; }
        // 80 / 96 = the narrowest channel width. Keep this in sync with
        // MixerStrip so a pinch-out always responds immediately at the limit.
        const float next = juce::jlimit(80.f/96.f, 1.8f,
                                         startScale * second.getDistanceFrom(first) / startDistance);
        if (std::abs(next - scale) < 0.008f) return;
        scale = next;
        if (resizeChannels) resizeChannels(scale);
        // Pin the relative point in the strip bank at the original pinch
        // centre. Never promote a trailing single finger into a scroll.
        if (auto* vp = pinchViewport.getComponent())
            if (auto* bank = vp->getViewedComponent())
                vp->setViewPosition(juce::jmax(0, juce::roundToInt(anchor * bank->getWidth() - focusX)),
                                    vp->getViewPositionY());
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch()) return;
        if (touches.erase(e.source.getIndex()) == 0) return;
        if (touches.size() == 2) beginPinch();
        if (touches.empty()) cancel();
    }
private:
    void beginPinch()
    {
        pinching = true;
        portrait = usesPortraitRows && usesPortraitRows();
        const auto span = touches.rbegin()->second - touches.begin()->second;
        portraitPinch.begin(span.x, span.y);
        startDistance = span.getDistanceFromOrigin();
        startScale = scale;
        if (!portrait)
            if (auto* vp = pinchViewport.getComponent())
                if (auto* bank = vp->getViewedComponent())
                {
                    const auto centre = (touches.begin()->second + touches.rbegin()->second) * .5f;
                    focusX = vp->getLocalPoint(nullptr, centre).x;
                    anchor = (vp->getViewPositionX() + focusX) / (float)juce::jmax(1, bank->getWidth());
                }
    }

    std::map<int, juce::Point<float>> touches;
    juce::Component::SafePointer<juce::Viewport> pinchViewport;
    float anchor = 0.f, focusX = 0.f;
    mobile::PortraitMixerPinch portraitPinch;
    bool pinching = false, portrait = false;
    float scale = 1.f, portraitWidthScale_ = 1.f;
    float startDistance = 0.f, startScale = 1.f;
};
}
