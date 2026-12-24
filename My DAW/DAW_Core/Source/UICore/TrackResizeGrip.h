#pragma once

#include <JuceHeader.h>
#include "CursorThemeCore.h"
#include <optional>

namespace DAW
{
// A separate target keeps an edge press out of row selection, reorder, fader
// and hold-menu paths. Movement is in screen space as the target itself moves.
class TrackResizeGrip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit TrackResizeGrip(bool width) : horizontal(width)
    {
        setAlwaysOnTop(true);
        setViewportIgnoreDragFlag(true);
        setMouseCursor(horizontal ? CursorThemeCore::getResizeWE() : CursorThemeCore::getResizeNS());
        setTooltip(horizontal ? "Drag to resize channel width" : "Drag to resize track height");
    }

    std::function<void(int travel, bool begin)> resize;
    std::function<bool(const juce::MouseEvent&)> blocked;

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!resize || e.mods.isPopupMenu() || suppressed(e)) { cancel(); return; }
        owner = e.source;
        start = position(e);
        repaint();
        resize(0, true);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!owner || *owner != e.source) return;
        if (suppressed(e)) { cancel(); return; }
        if (resize) resize(position(e) - start, false);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (owner && *owner == e.source) cancel();
    }

    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    void visibilityChanged() override { if (!isShowing()) cancel(); }

    void paint(juce::Graphics& g) override
    {
        g.setColour(juce::Colour(0xfff9e2b6).withAlpha(owner || isMouseOver() ? .9f : .32f));
        const auto strip = getLocalBounds().toFloat();
        const auto line = horizontal ? strip.withSizeKeepingCentre(2.f, juce::jmin(34.f, strip.getHeight() * .45f))
                                     : strip.withSizeKeepingCentre(juce::jmin(48.f, strip.getWidth() * .45f), 2.f);
        g.fillRoundedRectangle(line, 1.f);
    }

private:
    const bool horizontal;
    int start = 0;
    std::optional<juce::MouseInputSource> owner;
    int position(const juce::MouseEvent& e) const { return horizontal ? e.getScreenX() : e.getScreenY(); }
    bool suppressed(const juce::MouseEvent& e) const
    {
        return (blocked && blocked(e)) || (e.source.isTouch()
            && juce::Desktop::getInstance().getNumDraggingMouseSources() > 1);
    }
    void cancel() { owner.reset(); repaint(); }
};
}
