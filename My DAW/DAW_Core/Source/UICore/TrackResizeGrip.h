#pragma once

#include <JuceHeader.h>
#include "CursorThemeCore.h"
#include "MobilePanelGeometry.h"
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
        setTooltip(horizontal ? "Drag for channel width. Double-click or double-tap to reset."
                              : "Drag for track height. Double-click or double-tap to reset.");
    }

    std::function<void(int travel, bool begin)> resize;
    std::function<void()> reset;
    std::function<bool(const juce::MouseEvent&)> blocked;

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!resize || e.mods.isPopupMenu() || suppressed(e)) { cancel(); return; }
        if (lastType != e.source.getType()) taps.clear();
        lastType = e.source.getType();
        owner = e.source;
        down = e.getScreenPosition();
        moved = false;
        repaint();
        resize(0, true);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!owner || *owner != e.source) return;
        if (suppressed(e)) { cancel(); return; }
        const auto delta = e.getScreenPosition() - down;
        // A small amount of touch jitter is still a tap. Never reinterpret
        // a completed drag, even if it returns to its original location.
        if (!moved && delta.getDistanceFromOrigin() < (e.source.isMouse() ? 1 : 5)) return;
        moved = true;
        taps.clear();
        if (resize) resize(horizontal ? delta.x : delta.y, false);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!owner || *owner != e.source) return;
        const auto p = e.getScreenPosition();
        const bool clean = !moved && !suppressed(e) && !e.mods.isPopupMenu()
            && p.getDistanceFrom(down) < (e.source.isMouse() ? 2 : 6)
            && e.getLengthOfMousePress() <= 350;
        owner.reset();
        repaint();
        const bool pair = taps.release(e.eventTime.toMilliseconds(), p.x, p.y, clean);
        if (pair && reset) reset();
    }

    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    void visibilityChanged() override { if (!isShowing()) cancel(); }

    void paint(juce::Graphics& g) override
    {
        const auto strip = getLocalBounds().toFloat();
        const auto line = horizontal ? strip.withSizeKeepingCentre(2.4f, juce::jmin(34.f, strip.getHeight() * .45f))
                                     : strip.withSizeKeepingCentre(juce::jmin(48.f, strip.getWidth() * .45f), 2.4f);
        g.setColour(juce::Colour(0x79090a18));
        g.fillRoundedRectangle(line.expanded(1.f), 2.2f);
        g.setColour(juce::Colour(0xfff9e2b6).withAlpha(owner || isMouseOver() ? 1.f : .58f));
        g.fillRoundedRectangle(line, 1.2f);
    }

private:
    const bool horizontal;
    juce::Point<int> down;
    bool moved = false;
    mobile::FaderTapPair taps;
    juce::MouseInputSource::InputSourceType lastType = juce::MouseInputSource::mouse;
    std::optional<juce::MouseInputSource> owner;
    bool suppressed(const juce::MouseEvent& e) const
    {
        return (blocked && blocked(e)) || (e.source.isTouch()
            && juce::Desktop::getInstance().getNumDraggingMouseSources() > 1);
    }
    void cancel() { owner.reset(); taps.clear(); repaint(); }
};
}
