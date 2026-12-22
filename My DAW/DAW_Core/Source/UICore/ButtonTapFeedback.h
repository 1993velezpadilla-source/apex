#pragma once
#include <JuceHeader.h>
#include "FloatingGlass.h"
#include "MobilePanelGeometry.h"

namespace DAW
{
// Paint-only feedback for controls drawn by their parent. The host's gesture
// gate remains the only authority for clicks, drags and multi-touch.
class ButtonTapFeedback final : private juce::Timer
{
public:
    explicit ButtonTapFeedback(juce::Component& owner) : owner_(owner) {}

    void press(juce::Rectangle<float> target)
    {
        clear();
        if (target.getWidth() < 8.f || target.getHeight() < 8.f) return;
        // Keep the highlight near the glyph even on a full-width tablet deck.
        target_ = target.withSizeKeepingCentre(juce::jmin(88.f, target.getWidth()), target.getHeight());
        strength_ = 1.f;
        refresh();
    }

    void release(bool accepted)
    {
        if (!accepted) { clear(); return; }
        if (target_.isEmpty()) return;
        releasedAt_ = juce::Time::getMillisecondCounter();
        startTimerHz(30);
    }

    void clear()
    {
        if (target_.isEmpty()) return;
        stopTimer();
        refresh();
        target_ = {};
    }

    void paint(juce::Graphics& g) const
    {
        if (target_.isEmpty() || !g.clipRegionIntersects(target_.getSmallestIntegerContainer())) return;
        const auto face = target_.reduced(2.f);
        const float radius = juce::jmin(9.f, face.getHeight() * .26f);
        g.setColour(juce::Colour(0xffb987ff).withAlpha(.24f * strength_));
        g.fillRoundedRectangle(face, radius);
        auto edge = floatingglass::spectrum(face);
        edge.multiplyOpacity(strength_);
        g.setGradientFill(edge);
        g.drawRoundedRectangle(face, radius, 1.6f);
    }

private:
    void refresh() { owner_.repaint(target_.getSmallestIntegerContainer()); }

    void timerCallback() override
    {
        strength_ = mobile::launcherReleaseStrength(juce::Time::getMillisecondCounter() - releasedAt_);
        if (strength_ <= 0.f || !owner_.isShowing()) clear();
        else refresh();
    }

    juce::Component& owner_;
    juce::Rectangle<float> target_;
    juce::uint32 releasedAt_ = 0;
    float strength_ = 0.f;
};
} // namespace DAW
