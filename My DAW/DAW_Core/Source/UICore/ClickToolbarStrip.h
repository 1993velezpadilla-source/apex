#pragma once
#include <JuceHeader.h>
#include "../ClickCore/ClickStateModel.h"
#include "../ThemeCore/Theme.h"
#include "ToolbarPress.h"

namespace DAW {

class ClickToolbarStrip : public juce::Component
{
public:
    explicit ClickToolbarStrip(ClickStateModel& state)
        : state_(state)
    {
        startTimerHz(60);
    }

    void paint(juce::Graphics& g) override
    {
        auto& t = Theme::getInstance();
        auto& a = t.apex;
        const auto mode = state_.getActiveMode();
        const auto bars = state_.getCountInBars();
        const bool muted = state_.muted.load(std::memory_order_relaxed);

        // Click state: idle dark / record-armed magenta / all-on activeGreen
        juce::Colour clickColour = mode == ClickActiveMode::Off ? a.color.panelC
            : mode == ClickActiveMode::OnDuringRecord ? a.color.magenta
            : a.color.activeGreen;
        if (muted) clickColour = a.color.textMuted;

        g.setColour(clickColour);
        g.fillRoundedRectangle(clickBounds_.toFloat(), a.metric.radiusControl);
        g.setColour(a.color.borderSoftA);
        g.drawRoundedRectangle(clickBounds_.toFloat(), a.metric.radiusControl, a.metric.strokeThin);
        g.setColour(mode == ClickActiveMode::Off ? a.color.textSecondary : a.color.deepestA);
        g.setFont(t.fonts.small);
        g.drawText(muted ? "Mute" : mode == ClickActiveMode::Off ? "Click" : mode == ClickActiveMode::OnDuringRecord ? "Rec" : "All",
                   clickBounds_, juce::Justification::centred);

        g.setColour(a.color.panelC);
        g.fillRoundedRectangle(countBounds_.toFloat(), a.metric.radiusControl);
        g.setColour(a.color.borderSoftA);
        g.drawRoundedRectangle(countBounds_.toFloat(), a.metric.radiusControl, a.metric.strokeThin);
        g.setColour(a.color.textPrimary);
        g.drawText(bars == ClickCountInBars::None ? "0" : juce::String((int) bars) + "b",
                   countBounds_, juce::Justification::centred);

        auto volArea = volumeBounds_.toFloat();
        g.setColour(a.color.panelC);
        g.fillRoundedRectangle(volArea, 3.0f);
        const float v = juce::jlimit(0.0f, 1.0f, state_.volumeLinear.load(std::memory_order_relaxed));
        g.setColour(a.color.violet.withAlpha(0.85f));
        g.fillRoundedRectangle(volArea.withWidth(volArea.getWidth() * v), 3.0f);
        g.setColour(a.color.borderSoftA);
        g.drawRoundedRectangle(volArea, 3.0f, 1.0f);
        press_.paint(g);
    }

    void resized() override
    {
        press_.cancel();
        auto b = getLocalBounds();
        clickBounds_ = b.removeFromLeft(42).reduced(1, 4);
        countBounds_ = b.removeFromLeft(30).reduced(1, 4);
        volumeBounds_ = b.removeFromLeft(54).reduced(3, 12);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        dragStartVolume_ = state_.volumeLinear.load(std::memory_order_relaxed);
        if (ApexPointerPolicy::isDirect(e) && !e.mods.isRightButtonDown())
        {
            const auto click = hitArea(clickBounds_, e);
            const auto count = hitArea(countBounds_, e);
            const auto volume = hitArea(volumeBounds_, e);
            if (click.contains(e.getPosition())) press_.begin(e, click, "Metronome");
            else if (count.contains(e.getPosition())) press_.begin(e, count, "Count-in");
            else if (volume.contains(e.getPosition())) press_.begin(e, volume, "Metronome volume");
            return;
        }
        activate(e);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (ApexPointerPolicy::isDirect(e) && press_.release(e)) activate(e);
    }

    void visibilityChanged() override { if (!isShowing()) press_.cancel(); }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (ApexPointerPolicy::isDirect(e) && press_.move(e)) return;
        if (!hitArea(volumeBounds_, e).contains(e.getMouseDownPosition())) return;
        const float v = juce::jlimit(0.0f, 1.0f, dragStartVolume_ + (float) e.getDistanceFromDragStartX() * 0.01f);
        state_.volumeLinear.store(v, std::memory_order_relaxed);
        repaint();
    }

private:
    // Use the full height of the strip for direct input, including the
    // padding above and below the narrow volume meter.
    juce::Rectangle<int> hitArea(juce::Rectangle<int> slot, const juce::MouseEvent& e) const
    {
        if (!ApexPointerPolicy::isDirect(e) || slot.getWidth() <= 0) return slot;
        const int margin = slot == volumeBounds_ ? 3 : 1;
        return getLocalBounds().getIntersection(slot.withY(0).withHeight(getHeight()).expanded(margin, 0));
    }

    void activate(const juce::MouseEvent& e)
    {
        if (hitArea(clickBounds_, e).contains(e.getPosition()))
        {
            if (e.mods.isRightButtonDown())
            {
                state_.muted.store(!state_.muted.load(std::memory_order_relaxed), std::memory_order_relaxed);
            }
            else
            {
                const int next = ((int) state_.getActiveMode() + 1) % 3;
                state_.activeMode.store(next, std::memory_order_relaxed);
            }
            repaint();
        }
        else if (hitArea(countBounds_, e).contains(e.getPosition()))
        {
            const int current = (int) state_.getCountInBars();
            const int next = current == 0 ? 1 : current == 1 ? 2 : current == 2 ? 4 : 0;
            state_.countInBars.store(next, std::memory_order_relaxed);
            repaint();
        }
    }

    class Timer final : public juce::Timer {};
    void startTimerHz(int hz) { timer_.owner = this; timer_.startTimerHz(hz); }
    struct RepaintTimer final : public juce::Timer
    {
        ClickToolbarStrip* owner = nullptr;
        void timerCallback() override { if (owner) owner->repaint(); }
    } timer_;

    phoneui::ToolbarPress press_{*this};
    ClickStateModel& state_;
    juce::Rectangle<int> clickBounds_;
    juce::Rectangle<int> countBounds_;
    juce::Rectangle<int> volumeBounds_;
    float dragStartVolume_ { 0.6f };
};

} // namespace DAW
