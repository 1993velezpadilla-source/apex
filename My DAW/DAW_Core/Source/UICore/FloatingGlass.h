#pragma once
#include "GraphicsQuality.h"
#include "ApexLitePaint.h"
#include "FxHologram.h"

// Paint helpers only. Hosts retain ownership of their children, drag zones
// and resize edges. All coordinates are local to the supplied surface.
namespace DAW::floatingglass
{
using Area = juce::Rectangle<float>;
using Ink = juce::Colour;

inline juce::ColourGradient spectrum(Area b)
{
    juce::ColourGradient light(Ink(0xffff2099),b.getX(),b.getY()+b.getHeight()*.18f,
                               Ink(0xff0ce6ff),b.getRight(),b.getBottom()-b.getHeight()*.20f,false);
    light.addColour(.19,Ink(0xffff55cc));
    light.addColour(.46,Ink(0xffaf62ff));
    light.addColour(.66,Ink(0xff797bff));
    light.addColour(.90,Ink(0xff61f4ff));
    return light;
}

inline float corner(float inset) noexcept
{
    return juce::jlimit(6.f,16.f,2.f*inset);
}

inline void frame(juce::Graphics& g, Area b, float inset)
{
    if (b.isEmpty()) return;
    juce::Graphics::ScopedSaveState save(g);
    const auto radius = corner(inset);
    if (::DAW::graphics::isLite())
    {
        g.setColour(lite::panel);
        g.fillRoundedRectangle(b.reduced(.75f), radius);
    }
    else
    {
        juce::ColourGradient body(Ink(0xff241128),b.getTopLeft(),Ink(0xff071a27),b.getBottomRight(),false);
        body.addColour(.23,Ink(0xff110e20));
        body.addColour(.63,Ink(0xff0b0a19));
        g.setGradientFill(body);
        g.fillRoundedRectangle(b.reduced(.75f),radius);
        // A shallow reflection inside the frame. The content remains opaque.
        auto halo = spectrum(b);
        halo.multiplyOpacity(.095f);
        g.setGradientFill(halo);
        const float width = juce::jmin(8.f,inset);
        g.drawRoundedRectangle(b.reduced(1.f+width*.5f),radius-width*.5f,width);
    }
}

inline void rim(juce::Graphics& g, Area b, float inset)
{
    if (b.getWidth()<8.f || b.getHeight()<8.f) return;
    // Repainting a meter or an editor in the middle must not rebuild the rim.
    if (b.reduced(inset).contains(g.getClipBounds().toFloat())) return;
    if (::DAW::graphics::isLite())
    {
        juce::Graphics::ScopedSaveState save(g);
        g.setColour(lite::edge);
        g.drawRoundedRectangle(b.reduced(1.f), corner(inset), 1.f);
    }
    else
    {
        juce::Graphics::ScopedSaveState save(g);
        const float radius = corner(inset);
        const auto edge = b.reduced(1.65f);
        const auto light = spectrum(b);
        auto trace = [&](float thickness, float opacity)
        {
            auto grad = light;
            grad.multiplyOpacity(opacity);
            g.setGradientFill(grad);
            g.drawRoundedRectangle(edge,radius,thickness);
        };
        g.reduceClipRegion(b.getSmallestIntegerContainer());
        trace(juce::jmin(9.f,inset*1.6f),.15f);
        trace(3.4f,.25f);
        trace(1.2f,1.f);
        g.setColour(Ink(0x69fffaff));
        g.drawRoundedRectangle(edge.reduced(.5f),radius-.5f,.48f);
        // Reflected highlights live on the bezel, outside the usable controls.
        const auto glint = [&](float x,float y)
        {
            const float extent = juce::jmin(26.f,b.getWidth()*.08f);
            juce::ColourGradient gleam(Ink(0x00f5edff),x-extent,y,Ink(0x00e2faff),x+extent,y,false);
            gleam.addColour(.36,Ink(0x79fff2ff));
            gleam.addColour(.5,Ink(0xffffffff));
            gleam.addColour(.64,Ink(0x79e2faff));
            g.setGradientFill(gleam);
            g.fillRoundedRectangle(x-extent,y-.8f,extent*2.f,1.6f,.8f);
            const float size = juce::jmin(inset,5.f);
            g.setGradientFill(juce::ColourGradient(Ink(0xbbffffff),x,y,Ink(0x00ffd4ff),x+size,y,true));
            g.fillEllipse(x-size,y-size,2.f*size,2.f*size);
        };
        glint(b.getX()+b.getWidth()*.15f,edge.getY());
        glint(b.getX()+b.getWidth()*.79f,edge.getBottom());
    }
}

inline void header(juce::Graphics& g, Area b)
{
    if (b.isEmpty()) return;
    juce::Graphics::ScopedSaveState save(g);
    if (::DAW::graphics::isLite())
    {
        g.setColour(lite::control);
        g.fillRoundedRectangle(b, 5.f);
        g.setColour(lite::edge);
        g.fillRect(b.withTrimmedLeft(4.f).withTrimmedRight(4.f).withTop(b.getBottom()-1.f));
    }
    else
    {
        juce::ColourGradient wash(Ink(0xff37132f),b.getTopLeft(),Ink(0xff0b2940),b.getTopRight(),false);
        wash.addColour(.26,Ink(0xff20132e));
        wash.addColour(.54,Ink(0xff141126));
        wash.addColour(.74,Ink(0xff17162f));
        g.setGradientFill(wash);
        g.fillRoundedRectangle(b,7.f);
        juce::ColourGradient reflection(Ink(0x20e6c5ff),b.getTopLeft(),Ink(0x80080615),b.getBottomLeft(),false);
        reflection.addColour(.24,Ink(0x00c795ff));
        g.setGradientFill(reflection);
        g.fillRoundedRectangle(b,7.f);
        auto line = spectrum(b);
        line.multiplyOpacity(.76f);
        g.setGradientFill(line);
        g.fillRect(b.getX()+4.f,b.getBottom()-1.f,juce::jmax(0.f,b.getWidth()-8.f),1.f);
    }
}

inline void button(juce::Graphics& g, Area b, bool active, bool hot)
{
    if (b.getWidth()<3.f || b.getHeight()<3.f) return;
    juce::Graphics::ScopedSaveState save(g);
    if (::DAW::graphics::isLite())
    {
        lite::button(g, b.reduced(.65f), active, hot);
    }
    else
    {
        const auto r = b.reduced(.65f);
        const float radius = juce::jmin(8.f,r.getHeight()*.28f);
        juce::ColourGradient face(Ink(active ? 0xff602255 : hot ? 0xff423358 : 0xff30263f),r.getTopLeft(),
                                  Ink(active ? 0xff280f2e : 0xff100f20),r.getBottomLeft(),false);
        face.addColour(.65,Ink(active ? 0xff371235 : hot ? 0xff251935 : 0xff171429));
        g.setGradientFill(face);
        g.fillRoundedRectangle(r,radius);
        const auto edge = Ink(active ? 0xffff39a2 : hot ? 0xffc1a5fa : 0xff615575);
        if (active || hot)
        {
            g.setColour(edge.withAlpha(.13f));
            g.drawRoundedRectangle(r.reduced(.65f),radius-.65f,2.8f);
        }
        g.setGradientFill(juce::ColourGradient(edge,r.getTopLeft(),
                            active ? Ink(0xffbe6aff) : edge.withAlpha(.42f),r.getBottomRight(),false));
        g.drawRoundedRectangle(r,radius,active ? 1.25f : .9f);
    }
}

inline void title(juce::Graphics& g, Area area, const juce::String& text, float fontHeight=14.f)
{
    if (area.isEmpty()) return;
    juce::Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(area.getSmallestIntegerContainer());
    const juce::Font type(juce::FontOptions(fontHeight,juce::Font::bold));
    const float width = juce::GlyphArrangement::getStringWidth(type,text);
    const float eyeW = juce::jmin(33.f,area.getHeight()*1.18f);
    if (area.getWidth() >= 82.f && area.getHeight() >= 13.f)
    {
        const float group = juce::jmin(area.getWidth(),width+eyeW+7.f);
        area = area.withSizeKeepingCentre(group,area.getHeight());
        const auto mark = area.removeFromLeft(eyeW);
        fxglass::eye(g,mark.withSizeKeepingCentre(eyeW,eyeW*.394f));
        area.removeFromLeft(7.f);
    }
    g.setFont(type);
    g.setColour(Ink(0xfffaf7ff));
    g.drawText(text,area,juce::Justification::centred,true);
}
}
