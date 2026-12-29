#pragma once
#include "../UICore/GraphicsQuality.h"
#include <JuceHeader.h>
#include "ApexLitePluginPaint.h"
#include "../UICore/ApexSelectionSheet.h"
#include "ApexEvoEyeStamp.h"

namespace APEX::SpaceUI
{
inline juce::Colour accent() { return juce::Colour (0xffff309b); }
inline juce::Colour violet() { return juce::Colour (0xffae82ff); }
inline juce::Colour muted() { return juce::Colour (0xffa5a0b7); }
inline void text (juce::Graphics& g, const juce::String& s, juce::Rectangle<int> r,
                  float size = 11, juce::Colour colour = juce::Colour (0xfff1eaf8),
                  juce::Justification align = juce::Justification::centredLeft)
{
    if (::DAW::graphics::isLite() && !g.clipRegionIntersects(r)) return;
    g.setColour (colour); g.setFont (juce::FontOptions (size));
    g.drawText (s, r, align, true);
}
inline void surface (juce::Graphics& g, juce::Rectangle<int> rect)
{
    if (::DAW::graphics::isLite())
    {
        LitePluginPaint::plate(g,rect.toFloat());
    }
    else
    {
        const auto r = rect.toFloat().reduced (.5f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d162a),r.getTopLeft(),
            juce::Colour (0xff0e0d18),r.getBottomRight(),false));
        g.fillRoundedRectangle (r, 12);
        g.setColour (juce::Colour (0xff393045)); g.drawRoundedRectangle (r,12,1);
    }
}
inline void header (juce::Graphics& g, juce::Rectangle<int> rect, const char* name)
{
    if (::DAW::graphics::isLite())
    {
        g.fillAll (LitePluginPaint::panel);
        if (!g.clipRegionIntersects(rect)) return;
    }
    else
    {
        g.fillAll (juce::Colour (0xff0b0a12));
    }
    auto a = rect.reduced (12,0);
    text (g,"APEX",a.removeFromLeft (62),20,accent());
    const bool compact = rect.getWidth()<420;
    text (g,name,a.removeFromLeft (compact ? 184 : 250),compact ? 14.f : 17.f);
    if (a.getWidth()>62)
        APEX::Branding::EvoEyeStamp::paint (g,a.removeFromRight (68).reduced (0,8).toFloat());
    g.setColour (juce::Colour (0xff30213e));
    g.fillRect (rect.getX(),rect.getBottom()-1,rect.getWidth(),1);
}

// Bounded, searchable APEX picker for every selector. Choices commit on release.
class Choice final : public juce::TextButton
{
public:
    std::function<void()> onChange;
    Choice()
    {
        onClick = [this]
        {
            std::vector<DAW::UI::ApexSelectionSheet::Choice> rows;
            for (int i=0;i<items.size();++i) rows.push_back ({i+1,items[i],getName(),true});
            juce::Component::SafePointer<Choice> safe (this);
            DAW::UI::ApexSelectionSheet::show (*this,getName(),std::move(rows),
                [safe](int id){if(safe && id>0)safe->setSelectedId(id,juce::sendNotification);},selected);
        };
    }
    void addItemList (const juce::StringArray& list,int) { items=list; }
    int getSelectedId() const { return selected; }
    void setSelectedId (int id,juce::NotificationType notification=juce::sendNotification)
    {
        if(id<1 || id>items.size() || id==selected)return;
        selected=id;setButtonText(items[id-1]+"  "+juce::String::charToString(0x2304));
        if(notification!=juce::dontSendNotification && onChange)onChange();
    }
    void setJustificationType (juce::Justification) {}
private:
    juce::StringArray items;
    int selected=0;
};
class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xfff3eefa));
        setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);
        setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
        setColour(juce::Slider::textBoxHighlightColourId,juce::Colour(0xff643c8e));
    }
    juce::Slider::SliderLayout getSliderLayout(juce::Slider& slider) override
    {
        auto layout=juce::LookAndFeel_V4::getSliderLayout(slider);
        // Short hosts retain a proper dial and place the editable value beside it.
        if(slider.getHeight()<80 && slider.getWidth()>=128)
        {
            layout.sliderBounds={0,0,52,slider.getHeight()};
            layout.textBoxBounds={52,(slider.getHeight()-22)/2,slider.getWidth()-52,22};
        }
        return layout;
    }
    void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,
                          float pos,float start,float end,juce::Slider&) override
    {
        const float r=std::clamp(std::min(w,h)*.34f,9.f,27.f);
        const float cx=x+w*.5f,cy=y+h*.5f;
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::dial(g,cx,cy,r,start,end,pos,violet());
        }
        else
        {
            const auto dial=juce::Rectangle<float>(r*2,r*2).withCentre({cx,cy});
            g.setColour(juce::Colour(0x99000000));g.fillEllipse(dial.translated(0,3).expanded(3));
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff574564),dial.getTopLeft(),
                                juce::Colour(0xff12101b),dial.getBottomRight(),false));
            g.fillEllipse(dial);
            g.setColour(juce::Colour(0xff62536e));g.drawEllipse(dial.reduced(2),.7f);
            const float angle=start+(end-start)*pos;
            auto arc=[&](float a,float b,juce::Colour c,float line){
                juce::Path p;p.addCentredArc(cx,cy,r+3,r+3,0,a,b,true);
                g.setColour(c);g.strokePath(p,juce::PathStrokeType(line,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));};
            arc(start,end,juce::Colour(0xff40334d),3);
            arc(start,angle,violet(),3);
            g.setColour(juce::Colours::white);
            g.drawLine(cx+std::sin(angle)*r*.48f,cy-std::cos(angle)*r*.48f,
                       cx+std::sin(angle)*r*.84f,cy-std::cos(angle)*r*.84f,2);
        }
    }
    void drawButtonBackground(juce::Graphics& g,juce::Button& b,const juce::Colour&,bool over,bool down) override
    {
        auto r=b.getLocalBounds().toFloat().reduced(1,2);
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::plate(g,r,down?LitePluginPaint::edge:LitePluginPaint::control,
                                   over?violet():LitePluginPaint::edge);
        }
        else
        {
            g.setColour(juce::Colour(down?0xff50305e:over?0xff30213e:0xff21172f));
            g.fillRoundedRectangle(r,10);
            g.setColour(juce::Colour(over?0xff9d73c6:0xff57416d));
            g.drawRoundedRectangle(r,10,.8f);
        }
    }
    void drawButtonText(juce::Graphics& g,juce::TextButton& b,bool,bool) override
    {
        text(g,b.getButtonText(),b.getLocalBounds().reduced(5,0),11.5f,
             juce::Colour(0xfff1eaf8),juce::Justification::centred);
    }
    void drawToggleButton(juce::Graphics& g,juce::ToggleButton& b,bool over,bool down) override
    {
        auto r=b.getLocalBounds().toFloat().reduced(1,2);
        const bool on=b.getToggleState();
        if (::DAW::graphics::isLite())
        {
            LitePluginPaint::plate(g,r,on?juce::Colour(0xff44244f):LitePluginPaint::control,
                                   on?LitePluginPaint::rose:over||down?violet():LitePluginPaint::edge);
        }
        else
        {
            g.setColour(juce::Colour(on?0xff44244f:0xff17131f));g.fillRoundedRectangle(r,10);
            g.setColour(on?accent():juce::Colour(over||down?0xff88649f:0xff44354f));
            g.drawRoundedRectangle(r,10,on?1.2f:.8f);
        }
        auto label=b.getButtonText();if(label.isEmpty())label="BYPASS";
        text(g,label,b.getLocalBounds().reduced(4,0),10.5f,
             on?juce::Colour(0xffffa5d3):muted(),juce::Justification::centred);
    }
};
inline void styleDial(juce::Slider& s)
{
    s.setTextBoxStyle(juce::Slider::TextBoxBelow,false,96,22);
    s.setMouseDragSensitivity(180);
    s.setScrollWheelEnabled(false);
    s.setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xfff3eefa));
    s.setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);
    s.setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
}
inline void dialLabel(juce::Graphics& g,const juce::Slider& s,const juce::String& name)
{
    text(g,name,s.getBounds().withHeight(16).translated(0,-17),10,muted(),juce::Justification::centred);
}
// Display and hit areas follow the live host. No scale-to-fit reference canvas.
template<size_t N, typename SliderType> void layoutDials(std::array<SliderType,N>& knobs,juce::Rectangle<int> area,
                                    int columns,const std::array<int,N>& order)
{
    const int rows=(int(N)+columns-1)/columns;
    for(int cell=0;cell<int(N);++cell)
    {
        const int col=cell%columns,row=cell/columns;
        auto tile=juce::Rectangle<int>(area.getX()+area.getWidth()*col/columns,
              area.getY()+area.getHeight()*row/rows,
              area.getWidth()*(col+1)/columns-area.getWidth()*col/columns,
              area.getHeight()*(row+1)/rows-area.getHeight()*row/rows).reduced(2,2);
        tile.removeFromTop(17);
        knobs[order[cell]].setBounds(tile);
    }
}
}
