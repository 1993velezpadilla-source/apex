#pragma once
#include <JuceHeader.h>
#include "../ThemeCore/Theme.h"
#include "CursorThemeCore.h"
#include "FloatingGlass.h"

namespace DAW {

/**
 * GlassMixerLookAndFeel — APEX signal-core identity.
 *
 * Applied globally to MixerWindow.  Only covers JUCE standard controls
 * (labels, scroll bars, etc.).  PanKnob and SmallButton are custom
 * juce::Component subclasses with their own paint() — they are governed
 * by useLegacyMixerSkin() inside MixerPanel.h.
 *
 * Palette contract: magenta = creative energy / selection, violet =
 * transformation, cyan/blue = signal precision. No champagne, no gold.
 */
class GlassMixerLookAndFeel : public ApexCursorLookAndFeel
{
public:
    GlassMixerLookAndFeel()
    {
        auto& a = Theme::getInstance().apex;

        // Label text: APEX primary text
        setColour(juce::Label::textColourId,          a.color.textPrimary);
        // Scroll bar — magenta thumb on deep rail
        setColour(juce::ScrollBar::thumbColourId,     a.color.magenta);
        setColour(juce::ScrollBar::trackColourId,     a.color.panelA);
        // Tooltip
        setColour(juce::TooltipWindow::backgroundColourId, juce::Colour(0xF00A0D15));
        setColour(juce::TooltipWindow::textColourId,       a.color.textPrimary);
        setColour(juce::TooltipWindow::outlineColourId,    a.color.borderSoftB);
    }

    // Retain the viewport track and thumb geometry at every scale.
    void drawScrollbar(juce::Graphics& g, juce::ScrollBar& /*bar*/,
                       int x, int y, int width, int height,
                       bool isScrollbarVertical, int thumbStartPosition, int thumbSize,
                       bool isMouseOver, bool isMouseDown) override
    {
        // Keep the full input area. Only the painted rail is slim.
        const bool hot = isMouseOver || isMouseDown;
        const auto bounds = juce::Rectangle<int>(x, y, width, height).toFloat();
        const float thickness = juce::jmin(hot ? 9.f : 6.f,
            isScrollbarVertical ? bounds.getWidth() : bounds.getHeight());
        if (thickness <= 0.f) return;
        const auto track = isScrollbarVertical
            ? bounds.withSizeKeepingCentre(thickness, bounds.getHeight())
            : bounds.withSizeKeepingCentre(bounds.getWidth(), thickness);
        g.setColour(juce::Colour(0xff1b1c29));
        g.fillRoundedRectangle(track, thickness * .5f);
        if (thumbSize <= 0) return;
        const auto thumb = isScrollbarVertical
            ? track.withY((float)(y + thumbStartPosition)).withHeight((float)thumbSize)
            : track.withX((float)(x + thumbStartPosition)).withWidth((float)thumbSize);
        auto fill = floatingglass::spectrum(thumb);
        fill.multiplyOpacity(hot ? 1.f : .72f);
        g.setGradientFill(fill);
        g.fillRoundedRectangle(thumb, thickness * .5f);
        if (!isScrollbarVertical && thumb.getWidth() > 34.f)
        {
            g.setColour(juce::Colour(0xbaffffff));
            g.fillRoundedRectangle(thumb.withSizeKeepingCentre(18.f,1.4f),.7f);
        }
    }

    void drawCornerResizer(juce::Graphics& g, int w, int h, bool /*isMouseOver*/, bool /*isMouseDragging*/) override
    {
        auto& a = Theme::getInstance().apex;
        g.fillAll(a.color.deepestB);

        const auto area = juce::Rectangle<float>(0.0f, 0.0f, (float)w, (float)h).reduced(2.0f);
        g.setColour(a.color.textPrimary.withAlpha(0.18f));
        g.drawLine(area.getRight() - 7.0f, area.getBottom(), area.getRight(), area.getBottom() - 7.0f, 1.0f);
        g.drawLine(area.getRight() - 3.5f, area.getBottom(), area.getRight(), area.getBottom() - 3.5f, 1.0f);
    }
};

} // namespace DAW
