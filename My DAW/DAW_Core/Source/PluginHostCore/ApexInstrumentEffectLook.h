#pragma once
#include "../UICore/ApexInstrumentSkin.h"
#include "ApexSpaceLookAndFeel.h"

namespace APEX::SpaceUI {
struct InstrumentFinish { juce::uint32 paper, accent, trace; };
inline constexpr InstrumentFinish haloFinish  {0xffe0e9eb,0xff286572,0xff8ad7d7};
inline constexpr InstrumentFinish fluxFinish  {0xfff3e5cd,0xff89551f,0xffedbf79};
inline constexpr InstrumentFinish clickFinish {0xfff3e4da,0xff92482f,0xffecab91};
inline constexpr InstrumentFinish bloomFinish {0xffe4eddf,0xff3b6945,0xffa7d498};
inline constexpr InstrumentFinish delayFinish {0xfff5e1e3,0xff97405b,0xfff2a3b5};
inline constexpr InstrumentFinish roomFinish  {0xffe1e9f0,0xff345e85,0xffa4c8ed};

inline constexpr InstrumentFinish preampFinish {0xfff4e7d8,0xff88482a,0xffefaf79};
inline constexpr InstrumentFinish sibilanceFinish {0xffe0eee8,0xff226555,0xff97dec6};
inline constexpr InstrumentFinish gateFinish {0xffe1e9f1,0xff325f88,0xffa6d3ee};

class InstrumentEffectLook final : public APEX::UI::InstrumentSkin {
public:
    explicit InstrumentEffectLook(InstrumentFinish f)
        : InstrumentSkin(juce::Colour(f.accent)),paper(f.paper),trace(f.trace) {}
    const juce::Colour paper,trace;
    juce::Colour chassis() const {
#if defined(APEX_LITE) && APEX_LITE
        return LitePluginPaint::panel;
#else
        return paper;
#endif
    }
    void prepareDial(juce::Slider& dial) {
        styleDial(dial);
        dial.setColour(juce::Slider::textBoxTextColourId,ink);
#if defined(APEX_LITE) && APEX_LITE
        dial.setColour(juce::Slider::textBoxHighlightColourId,accent.darker(.6f));
#else
        dial.setColour(juce::Slider::textBoxHighlightColourId,accent);
#endif
    }
    juce::Slider::SliderLayout getSliderLayout(juce::Slider& s) override {
        auto layout=juce::LookAndFeel_V4::getSliderLayout(s);
        if(s.getHeight()<80 && s.getWidth()>=128) {
            layout.sliderBounds={0,0,52,s.getHeight()};
            layout.textBoxBounds={52,(s.getHeight()-22)/2,s.getWidth()-52,22};
        }
        return layout;
    }
    void drawButtonBackground(juce::Graphics& g,juce::Button& b,const juce::Colour&,bool over,bool down) override {
#if defined(APEX_LITE) && APEX_LITE
        LitePluginPaint::plate(g,b.getLocalBounds().toFloat().reduced(1,2),
                               down?LitePluginPaint::edge:LitePluginPaint::control,
                               over?accent:LitePluginPaint::edge);
#else
        g.setColour(ink.withAlpha(down?.18f:over?.12f:.075f));
        g.fillRoundedRectangle(b.getLocalBounds().toFloat().reduced(1,2),6);
#endif
    }
    void drawButtonText(juce::Graphics& g,juce::TextButton& b,bool,bool) override {
        text(g,b.getButtonText(),b.getLocalBounds().reduced(4,0),13,ink,juce::Justification::centred);
    }
    void heading(juce::Graphics& g,juce::Rectangle<int> bounds,const juce::String& name) const {
        g.fillAll(chassis());
#if defined(APEX_LITE) && APEX_LITE
        if (!g.clipRegionIntersects(bounds)) return;
#endif
        auto area=bounds.reduced(13,0);
        auto mark=area.removeFromRight(48);
        g.setFont(juce::FontOptions(juce::jmin(27.f,bounds.getHeight()*.60f),juce::Font::bold));
        g.setColour(ink);g.drawFittedText(name,area,juce::Justification::centredLeft,1);
        text(g,"APEX",mark,14,accent,juce::Justification::centredRight);
    }
    void screen(juce::Graphics& g,juce::Rectangle<int> bounds) const {
#if defined(APEX_LITE) && APEX_LITE
        LitePluginPaint::plate(g,bounds.toFloat(),displayInk());
#else
        g.setColour(ink);g.fillRoundedRectangle(bounds.toFloat(),9);
#endif
    }
    void caption(juce::Graphics& g,const juce::Slider& dial,const char* name) const {
        text(g,name,dial.getBounds().withHeight(16).translated(0,-17),11,ink,juce::Justification::centred);
    }
};
}
