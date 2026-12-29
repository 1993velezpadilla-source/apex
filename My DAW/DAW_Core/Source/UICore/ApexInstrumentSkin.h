#pragma once
#include "GraphicsQuality.h"
#include <JuceHeader.h>
#include "../PluginHostCore/ApexLitePluginPaint.h"

namespace APEX::UI {
class InstrumentSkin : public juce::LookAndFeel_V4 {
public:
    explicit InstrumentSkin(juce::Colour c):classicAccent(c) { refreshPalette(); }
    void refreshPalette() {
        const bool lite = ::DAW::graphics::isLite();
        ink = lite ? LitePluginPaint::ink : juce::Colour(0xff1b2828);
        accent = lite ? classicAccent.interpolatedWith(ink, .46f) : classicAccent;
        setColour(juce::Slider::trackColourId,accent);
        setColour(juce::Slider::thumbColourId,accent);
        setColour(juce::Slider::backgroundColourId,lite ? LitePluginPaint::control : juce::Colour(0xffc3c9c2));
        setColour(juce::Slider::textBoxTextColourId,ink);
        setColour(juce::Slider::textBoxHighlightColourId,lite ? accent.darker(.6f) : accent);
        setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
    }
    const juce::Colour classicAccent;
    juce::Colour accent,ink{0xff1b2828};
    juce::Colour displayInk() const {
        if (::DAW::graphics::isLite()) return LitePluginPaint::canvas;
        return ink;
    }
    void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,float value,float start,float end,juce::Slider& slider) override {
        const float r=juce::jmin(w,h)*.39f,cx=x+w*.5f,cy=y+h*.5f;
        auto disc=juce::Rectangle<float>(2*r,2*r).withCentre({cx,cy});
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::dial(g,cx,cy,r,start,end,value,accent);
        }
        else
        {
            for(int i=0;i<=32;++i) {
                const float angle=start+(end-start)*float(i)/32;
                auto point=[&](float radius){return juce::Point<float>(cx+radius*std::sin(angle),cy-radius*std::cos(angle));};
                g.setColour(i<=32*value?accent:ink.withAlpha(.22f));
                g.drawLine({point(r+4),point(r+((i%4)==0?10:7))},i%4==0?1.7f:1.f);
            }
            g.setColour(ink.withAlpha(.18f));g.fillEllipse(disc.translated(1,3));
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff394444),disc.getTopLeft(),juce::Colour(0xff172020),disc.getBottomRight(),false));
            g.fillEllipse(disc);
            const float angle=start+(end-start)*value;
            g.setColour(juce::Colours::white);
            g.drawLine(cx+r*.78f*std::sin(angle),cy-r*.78f*std::cos(angle),
                       cx+r*.94f*std::sin(angle),cy-r*.94f*std::cos(angle),2.5f);
        }
        if(slider.getTextBoxPosition()!=juce::Slider::NoTextBox) return;
        g.setFont(juce::FontOptions(juce::jlimit(13.f,33.f,r*.58f),juce::Font::bold));
        g.drawText(juce::String(juce::roundToInt(value*100))+"%",disc,juce::Justification::centred);
    }
    void drawToggleButton(juce::Graphics& g,juce::ToggleButton& b,bool over,bool down) override {
        auto r=b.getLocalBounds().toFloat().reduced(1,2);
        if (::DAW::graphics::isLite())
        {
            const bool on = b.getToggleState();
            LitePluginPaint::plate(g,r,on?accent:LitePluginPaint::control,over||down?ink:LitePluginPaint::edge);
            g.setColour(on?LitePluginPaint::canvas:ink);
            g.setFont(juce::FontOptions(14,juce::Font::bold));
        }
        else
        {
            g.setColour(b.getToggleState()?accent:ink.withAlpha(over||down?.16f:.07f));g.fillRoundedRectangle(r,6);
            g.setColour(b.getToggleState()?juce::Colours::white:ink);g.setFont(juce::FontOptions(14,juce::Font::bold));
        }
        g.drawText(b.getButtonText(),r,juce::Justification::centred);
    }
};

// Message thread only. Keep the existing editor, meter history and bindings
// alive while refreshing JUCE colour caches and any skin-dependent layout.
inline void refreshPluginAppearance(juce::Component& editor) {
    if (auto* skin = dynamic_cast<InstrumentSkin*>(&editor.getLookAndFeel()))
        skin->refreshPalette();
    editor.sendLookAndFeelChange();
    editor.resized();
    editor.repaint();
}
}
