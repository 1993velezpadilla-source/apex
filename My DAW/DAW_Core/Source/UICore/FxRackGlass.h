#pragma once
#include <JuceHeader.h>
#include "../PluginHostCore/ApexLitePluginPaint.h"
#include "FxHologram.h"
#include "GraphicsQuality.h"
#include "FxPanelInteractionCore.h"

namespace DAW::fxglass
{
inline void bloom(juce::Graphics& g, juce::Point<float> centre, float radius, juce::Colour colour)
{
    if (::DAW::graphics::isLite())
    {
        juce::ignoreUnused(g,centre,radius,colour);
    }
    else
    {
        if (radius <= 0.f || ::DAW::graphics::reduced()) return;
        g.setGradientFill(juce::ColourGradient(colour, centre, colour.withAlpha(0.f),
                                              centre.translated(radius, 0.f), true));
        g.fillEllipse(centre.x-radius, centre.y-radius, radius*2.f, radius*2.f);
    }
}

inline void grip(juce::Graphics& g, juce::Point<float> c, bool highlighted)
{
    g.setColour(juce::Colour(highlighted ? 0xfff9dbff : 0xff9682ae));
    for (int line = -1; line <= 1; ++line)
        for (float x : {-2.5f, 2.5f})
            g.fillEllipse(c.x+x-1.f, c.y+line*5.f-1.f, 2.f, 2.f);
}

inline void wetDial(juce::Graphics& g, juce::Rectangle<float> area, float wet, bool global)
{
    const float value = juce::jlimit(0.f, 1.f, wet);
    const bool inlineValue = !global && area.getWidth() >= 60.f;
    const auto c = inlineValue ? juce::Point<float>(area.getX()+14.f, area.getCentreY())
                               : area.getCentre().translated(0.f, -4.f);
    const float r = global ? juce::jmin(15.f, area.getHeight()*.32f) : inlineValue ? 11.5f : 10.f;
    if (r < 1.f) return;
    const auto accent = juce::Colour(global ? 0xffa22aff : 0xff17eaff);
    const float start = -juce::MathConstants<float>::pi * .75f;
    if (::DAW::graphics::isLite())
    {
        ::APEX::LitePluginPaint::dial(g,c.x,c.y,r,start,-start,value,accent);
    }
    else
    {
        const float angle = start - start * 2.f * value;
        const float weight = global ? 2.3f : 1.8f;
        juce::ColourGradient sphere(juce::Colour(0xff48445a), c.translated(-.42f*r,-.94f*r),
                                    juce::Colour(0xff080815),c.translated(.24f*r,.60f*r),true);
        sphere.addColour(.5,juce::Colour(0xff1a172a));
        g.setGradientFill(sphere);
        g.fillEllipse(c.x-r,c.y-r,2.f*r,2.f*r);
        auto arc = [&](float end, float width, juce::Colour colour)
        {
            const float outer = r + width*.5f;
            juce::Path path;
            path.addPieSegment({c.x-outer,c.y-outer,2.f*outer,2.f*outer},start,end,(outer-width)/outer);
            g.setColour(colour);
            g.fillPath(path);
        };
        arc(-start,weight,juce::Colour(0xff39334f));
        if (value > 0.f)
        {
            arc(angle,weight*3.f,accent.withAlpha(.09f));
            arc(angle,weight*1.8f,accent.withAlpha(.15f));
            arc(angle,weight,accent);
        }
        g.setColour(juce::Colour(0xffeeeaff));
        g.drawLine({c.getPointOnCircumference(r*.57f,angle),c.getPointOnCircumference(r,angle)},1.3f);
    }
    const auto valueBounds = inlineValue ? area.withTrimmedLeft(28.f)
        : juce::Rectangle<float>(c.x-18.f,c.y+r*.62f,36.f,13.f);
    g.setFont(juce::FontOptions(inlineValue || global ? 12.3f : 10.8f));
    g.drawText(juce::String(juce::roundToInt(value*100.f))+"%", valueBounds, juce::Justification::centred, false);
}

inline void slot(juce::Graphics& g, juce::Rectangle<int> area, const juce::String& name,
                 bool bypassed, float wet, bool selected, bool hovered)
{
    const fxpanel::RowLayout layout(area.getWidth());
    const auto card = area.toFloat().reduced(1.5f,4.f);
    if (card.isEmpty()) return;
    const float cy = card.getCentreY();
    if (::DAW::graphics::isLite())
    {
        ::APEX::LitePluginPaint::plate(g,card,::APEX::LitePluginPaint::control,
                                        selected ? ::APEX::LitePluginPaint::rose
                                                 : hovered ? juce::Colour(0xffb178e1) : ::APEX::LitePluginPaint::edge);
    }
    else
    {
        const float round = juce::jmin(16.f,card.getHeight()*.4f);
        juce::ColourGradient glass(juce::Colour(hovered ? 0xff382747 : 0xff251d38),0,card.getY(),
                                   juce::Colour(0xff201830),0,card.getBottom(),false);
        glass.addColour(.21,juce::Colour(hovered ? 0xff211836 : 0xff17132a));
        glass.addColour(.73,juce::Colour(0xff100e21));
        g.setGradientFill(glass);
        g.fillRoundedRectangle(card,round);
        const auto rim = juce::Colour(selected ? 0xffff41b2 : hovered ? 0xffb178e1 : 0xff614479);
        juce::ColourGradient edge(rim,card.getTopLeft(),rim.withAlpha(.55f),card.getBottomRight(),false);
        edge.addColour(.64,juce::Colour(selected ? 0xff9050ff : 0xff3b2d56));
        g.setGradientFill(edge);
        g.drawRoundedRectangle(card,round,selected ? 1.5f : .9f);
    }
    const auto region = [&](int start, int end)
    {
        return juce::Rectangle<float>(float(start),0.f,float(juce::jmax(0,end-start)),float(area.getHeight()));
    };
    grip(g,{layout.bypassStart*.5f+2.f,cy},hovered || selected);
    const auto power = region(layout.bypassStart,layout.bypassEnd).getCentre();
    const auto light = juce::Colour(bypassed ? 0xfffc778a : 0xff0af3c8);
    bloom(g,power,14.f,light.withAlpha(.13f));
    juce::Path button;
    button.addCentredArc(power.x,power.y,6.6f,6.6f,0.f,.66f,juce::MathConstants<float>::twoPi-.66f,true);
    button.startNewSubPath(power.x,power.y-8.f);
    button.lineTo(power.x,power.y-.7f);
    g.setColour(light);
    g.strokePath(button,juce::PathStrokeType(1.65f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    const auto nameArea = region(layout.bypassEnd-4,layout.mixStart-4);
    g.setColour(juce::Colour(bypassed ? 0xffb8acc7 : 0xfff8f5ff));
    g.setFont(juce::FontOptions(nameArea.getWidth()>75.f ? 15.3f : 12.5f,juce::Font::bold));
    g.drawFittedText(name,nameArea.toNearestInt(),juce::Justification::centredLeft,1,.88f);
    wetDial(g, region(layout.mixStart,layout.mixEnd),wet,false);
    const auto menu = region(layout.menuStart,layout.menuEnd).getCentre();
    g.setColour(juce::Colour(0xfff4eaff));
    for (float x : {-5.5f,0.f,5.5f}) g.fillEllipse(menu.x + x-1.4f,cy-1.4f,2.8f,2.8f);
}

inline void addEffect(juce::Graphics& g, juce::Rectangle<float> area, bool highlight)
{
    const auto b = area.reduced(5.f,4.f);
    if (b.isEmpty()) return;
    if (::DAW::graphics::isLite())
    {
        ::APEX::LitePluginPaint::plate(g,b,highlight ? ::APEX::LitePluginPaint::edge
                                                    : ::APEX::LitePluginPaint::control,
                                        ::APEX::LitePluginPaint::rose);
    }
    else
    {
        const float radius = b.getHeight()*.5f;
        const auto pink = juce::Colour(0xffff119d), violet = juce::Colour(0xff6046ff);
        juce::ColourGradient edge(pink,b.getTopLeft(),violet,b.getBottomRight(),false);
        edge.addColour(.53,juce::Colour(0xffd880ff));
        edge.addColour(.68,juce::Colour(0xff9c53ff));
        if (!::DAW::graphics::reduced())
        {
            g.setGradientFill(edge);
            g.setOpacity(highlight ? .20f : .08f);
            g.drawRoundedRectangle(b,radius,8.f);
            g.setOpacity(.20f);
            g.drawRoundedRectangle(b,radius,4.f);
        }
        juce::ColourGradient glass(juce::Colour(0xff2f102d),b.getTopLeft(),
                                   juce::Colour(0xff141236),b.getBottomRight(),false);
        glass.addColour(.52,juce::Colour(0xff111023));
        g.setGradientFill(glass);
        g.fillRoundedRectangle(b,radius);
        g.setGradientFill(edge);
        g.drawRoundedRectangle(b,radius,highlight ? 1.85f : 1.15f);
        bloom(g,b.getCentre().translated(0.f,-radius),9.f,juce::Colour(0x88e499ff));
    }
    g.setColour(juce::Colour(0xfffcf9ff));
    g.setFont(juce::FontOptions(juce::jmin(16.f,b.getHeight()*.55f),juce::Font::bold));
    g.drawText("+ ADD EFFECT",b,juce::Justification::centred);
}
}
