#pragma once
#include "../UICore/ToolbarPress.h"

namespace DAW::fxpanel
{
// The engine owns the freeze. This control only displays the current track's
// state and forwards a completed gesture on the message thread.
class TrackFreezeButton final : public juce::Button
{
public:
    enum Status { unavailable = -1, ready = 0, rendering = 1, frozen = 2, exporting = 3 };

    TrackFreezeButton() : juce::Button("Freeze Track")
    {
        setComponentID("trackFreeze");
        setWantsKeyboardFocus(true);
        setFreezeState(unavailable);
    }

    bool locked() const noexcept { return state_ == rendering || state_ == frozen || state_ == exporting; }
    int status() const noexcept { return state_; }

    void setFreezeState(int next)
    {
        if (state_ == next) return;
        // Completion during an in-flight Cancel tap must not unfreeze the result.
        cancelPress();
        state_ = next;
        const juce::String title = next == exporting ? "Export in progress"
                                 : next == frozen ? "Unfreeze Track"
                                 : next == rendering ? "Cancel Freeze" : "Freeze Track";
        const juce::String help = next == exporting
            ? "Wait until the render finishes to change this FX chain."
            : next == frozen
            ? "Restore live processing to edit this track and its effects."
            : next == rendering
            ? "Tap to stop rendering and keep the original track and effects."
            : "Tap to freeze the full chain and save CPU. For a partial freeze, choose Freeze Through Here in an effect menu. Tap again to unfreeze.";
        setTitle(title);
        setName(title);
        setButtonText(title);
        setDescription(help);
        setTooltip(title + "\n" + help);
        setEnabled(next != unavailable && next != exporting);
        repaint();
    }

    void cancelPress()
    {
        mousePress_ = false;
        press_.cancel();
        setState(buttonNormal);
    }

    // Give the snowflake a separate hit target even when the two captions
    // shrink to Save / Load or the existing single Presets control.
    static juce::Rectangle<int> takeFrom(juce::Rectangle<int>& row)
    {
        const auto button = row.removeFromRight(40);
        row.removeFromRight(4);
        return button;
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { cancelPress(); return; }
        if (!ApexPointerPolicy::isDirect(e))
        {
            mousePress_ = isEnabled();
            return juce::Button::mouseDown(e);
        }
        setState(press_.begin(e,getLocalBounds(),getTitle(),getDescription()) ? buttonDown : buttonNormal);
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!ApexPointerPolicy::isDirect(e))
        {
            if (mousePress_) juce::Button::mouseDrag(e);
            return;
        }
        if (!press_.move(e)) setState(buttonNormal);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!ApexPointerPolicy::isDirect(e))
        {
            if (!mousePress_) return;
            mousePress_ = false;
            return juce::Button::mouseUp(e);
        }
        setState(buttonNormal);
        // Dispatch synchronously so a queued click cannot target a later track.
        if (press_.release(e) && isShowing() && isEnabled()) internalClickCallback(e.mods);
    }
    void visibilityChanged() override
    {
        juce::Button::visibilityChanged();
        if (!isShowing()) cancelPress();
    }
    void moved() override { cancelPress(); }
    void resized() override { cancelPress(); juce::Button::resized(); }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto face = getLocalBounds().toFloat().reduced(1.f,2.f);
        const auto c = face.getCentre();
        const float r = juce::jmin(10.f,face.getWidth()*.36f,face.getHeight()*.36f);
        if (r < 2.f) return;
        const bool active = state_ == frozen;
        const bool busy = state_ == rendering;
        const bool hot = isEnabled() && (over || down || hasKeyboardFocus(false));
        const auto ice = juce::Colour(0xff72e8ff);
        const auto rim = busy ? juce::Colour(0xffffbf72) : ice;
        const auto ink = active ? juce::Colour(0xff082338) : rim.withAlpha(isEnabled() ? 1.f : .42f);
        g.setColour(active ? ice : juce::Colour(busy ? 0xff382619 : hot ? 0xff16384e : 0xff132338));
        g.fillRoundedRectangle(face,7.f);
        g.setColour(hot ? juce::Colours::white : rim.withAlpha(active || busy ? .88f : .44f));
        g.drawRoundedRectangle(face,7.f,hot ? 1.4f : 1.f);
        g.setColour(ink);
        if (busy)
        {
            g.drawEllipse(juce::Rectangle<float>(2*r,2*r).withCentre(c),1.5f);
            g.fillRoundedRectangle(juce::Rectangle<float>(r*.85f,r*.85f).withCentre(c),1.f);
        }
        else
        {
            juce::Path arm;
            arm.startNewSubPath(0,0); arm.lineTo(0,-r);
            arm.startNewSubPath(-r*.30f,-r*.83f);
            arm.lineTo(0,-r*.54f); arm.lineTo(r*.30f,-r*.83f);
            const juce::PathStrokeType stroke(1.55f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded);
            for (int i=0; i<6; ++i)
                g.strokePath(arm,stroke,juce::AffineTransform::rotation(i*juce::MathConstants<float>::pi/3.f)
                                            .translated(c.x,c.y));
        }
        press_.paint(g);
    }
private:
    int state_ = ready;
    bool mousePress_ = false;
    phoneui::ToolbarPress press_{*this};
};
}
