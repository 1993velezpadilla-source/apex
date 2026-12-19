#pragma once
#include <JuceHeader.h>

namespace DAW::NotesAppearance {
inline void icon(juce::Graphics& g,juce::Rectangle<float> bounds,juce::Colour colour)
{
    const auto page=bounds.reduced(bounds.getWidth()*.16f,bounds.getHeight()*.08f);
    g.setColour(colour.withAlpha(.12f));g.fillRoundedRectangle(page,3);
    g.setColour(colour);g.drawRoundedRectangle(page,3,1.5f);
    const float x=page.getX()+page.getWidth()*.25f;
    g.drawLine(x,page.getY()+2,x,page.getBottom()-2,1);
    for(int i=0;i<3;++i){const float y=page.getY()+page.getHeight()*(.35f+i*.18f);g.drawLine(x+3,y,page.getRight()-3,y,1);}
    for(int i=0;i<3;++i){const float y=page.getY()+page.getHeight()*(.22f+i*.28f);g.drawLine(page.getX()-2,y,page.getX()+3,y,1.5f);}
}
inline void bubble(juce::Graphics& g,juce::Rectangle<int> bounds,bool over,bool down)
{
    const auto r=bounds.toFloat().reduced(2);
    g.setGradientFill(juce::ColourGradient(juce::Colour(down?0xff4b275d:0xff30223f),r.getTopLeft(),juce::Colour(0xff11121e),r.getBottomRight(),false));
    g.fillRoundedRectangle(r,16);
    g.setColour(juce::Colour(over?0xffd39aff:0xff765384));g.drawRoundedRectangle(r,16,1.2f);
    icon(g,{r.getCentreX()-13,r.getY()+7,26,28},juce::Colour(0xffff82bd));
    g.setColour(juce::Colour(0xfff1eaf8));g.setFont(juce::FontOptions(10.5f));
    g.drawText("Notes",bounds.withTrimmedTop(38).withTrimmedBottom(5),juce::Justification::centred);
}
inline void page(juce::Graphics& g,juce::Rectangle<int> bounds)
{
    const auto r=bounds.toFloat();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff1b182a),r.getTopLeft(),
                                           juce::Colour(0xff10111d),r.getBottomRight(),false));
    g.fillRoundedRectangle(r,10);
    g.setColour(juce::Colour(0xff3e304b));g.drawRoundedRectangle(r.reduced(.5f),10,1);
    g.setColour(juce::Colour(0x55ff68ad));g.drawLine(r.getX()+14,r.getY()+12,r.getX()+14,r.getBottom()-12,1);
}
}
