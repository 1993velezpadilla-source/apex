#pragma once

#include <JuceHeader.h>
#include "MixerHardware.h"
#include "BubblegumSendGeometry.h"

namespace DAW::BubblegumGlass
{
using Box = juce::Rectangle<float>;
using Ink = juce::Colour;
using G = juce::Graphics;
using Point = juce::Point<float>;

inline Box disc(float x, float y, float r) noexcept { return { x-r, y-r, 2*r, 2*r }; }

inline void glow(G& g, float x, float y, float r, Ink tint)
{
    if constexpr (hardware::liteHardware) return;
    g.setGradientFill(juce::ColourGradient(tint, x, y, tint.withAlpha(0.f), x+r, y, true));
    g.fillEllipse(disc(x,y,r));
}

inline void lens(G& g, Box bounds, bool compact)
{
    const auto b = bounds.reduced(3.f);
    if (b.getWidth() < 8.f || b.getHeight() < 8.f) return;
    if constexpr (hardware::liteHardware)
    {
        g.setColour(Ink(0xff424755));
        g.drawRect(b, 1.f);
        g.setColour(Ink(0xff15171e));
        g.fillRect(b.reduced(1.f));
        return;
    }
    const float x=b.getX(), y=b.getY(), w=b.getWidth(), h=b.getHeight();
    const float lip=compact ? juce::jmin(26.f,h*.07f) : 8.f;
    const float c=juce::jmin(36.f,w*.14f,h*.16f);
    juce::Path p;
    if (!compact)
    {
        // A fixed corner keeps the rim clear of both header controls on ultrawide displays.
        p.addRoundedRectangle(b,juce::jmin(22.f,c));
    }
    else
    {
        p.startNewSubPath(x, y+c);
        p.cubicTo(x,y-c*.38f, x+w*.25f,y+1.f, x+w*.53f,y+lip*.34f);
        p.cubicTo(x+w*.86f,y+lip*.72f, x+w,y-1.f, x+w,y+c*1.2f);
        p.cubicTo(x+w,y+h*.41f, x+w-1.f,y+h*.72f, x+w-1.f,y+h-c);
        p.cubicTo(x+w-1.f,y+h-lip*.36f, x+w*.86f,y+h-lip*.45f, x+w*.61f,y+h-1.f);
        p.cubicTo(x+w*.35f,y+h+2.f, x+1.f,y+h-lip*.28f, x+1.f,y+h-c);
        p.cubicTo(x+1.f,y+h*.65f, x+4.f,y+h*.34f, x,y+c);
        p.closeSubPath();
    }
    juce::ColourGradient glass(Ink(0xfc381337),x,y,Ink(0xfc042338),x+w,y+h,false);
    glass.addColour(.28, Ink(0xfa120f24));
    glass.addColour(.54, Ink(0xfa0b0b18));
    glass.addColour(.78, Ink(0xfb090d1b));
    g.setGradientFill(glass);
    g.fillPath(p);
    auto reflection=[&](Ink shade, float px, float py, float radius)
    {
        g.setGradientFill(juce::ColourGradient(shade,px,py,shade.withAlpha(0.f),px+radius,py,true));
        g.fillPath(p);
    };
    reflection(Ink(0x83f51a9b), x+7.f, y+15.f, 58.f);
    reflection(Ink(0x653f30ff), x+w-16.f, y+24.f, 63.f);
    reflection(Ink(0x6900c9ff), x+w-20.f, y+h-9.f, 62.f);
    reflection(Ink(0x42b025fd), x+w*.34f, y+h+15.f, 60.f);
    juce::ColourGradient rim(Ink(0xffff198a),x,y+h*.4f,Ink(0xff05f5ff),x+w,y+h*.6f,false);
    rim.addColour(.26,Ink(0xffff4dfe)); rim.addColour(.54,Ink(0xff8864ff));
    rim.addColour(.80,Ink(0xff5f92ff));
    auto halo=rim;
    halo.multiplyOpacity(.105f);
    g.setGradientFill(halo); g.strokePath(p,juce::PathStrokeType(5.2f));
    g.setGradientFill(rim); g.strokePath(p,juce::PathStrokeType(1.15f));
    glow(g, x+c*.43f, y+c*.24f, 6.f, Ink(0x8dff52bf));
    glow(g, x+w-c*.36f, y+h-c*.48f, 6.f, Ink(0x941dfcff));
}

inline void emblem(G& g, Box b)
{
    if constexpr (!hardware::liteHardware)
    {
        const auto x=b.getCentreX(), y=b.getCentreY();
        glow(g,x,y,b.getWidth()*.53f,Ink(0x82eb00d2));
        juce::Path orbit;
        orbit.addEllipse(b.withSizeKeepingCentre(b.getWidth(), b.getHeight()*.53f));
        g.setGradientFill(juce::ColourGradient(Ink(0xc4ff308f),b.getX(),y,Ink(0xb26972ff),b.getRight(),y,false));
        g.strokePath(orbit,juce::PathStrokeType(.85f),juce::AffineTransform::rotation(-.37f,x,y));
    }
    hardware::apexEye(g,b.withSizeKeepingCentre(b.getWidth()*.77f,b.getHeight()*.57f),1.f);
}

inline void labels(G& g, Box area)
{
    auto centres = columns(area.getWidth());
    const auto text=[&](const char* label, float centre, float width)
    {
        g.drawFittedText(label,Box(area.getX()+centre-width*.5f,area.getY(),width,area.getHeight()).toNearestInt(),
                         juce::Justification::centred,1,.76f);
    };
    g.setFont(juce::Font(juce::FontOptions(area.getWidth()>245.f?12.8f:11.9f)));
    g.setColour(Ink(0xffe9e4f4));
    if (centres.sc>77.f) text("Destination", (centres.sc-23.f)*.5f, centres.sc-28.f);
    text("Sidechain",centres.sc, 55.f);
    text("Send",centres.knob, 36.f);
}

inline void scrollbar(G& g, Box track, Box thumb)
{
    if constexpr (hardware::liteHardware)
    {
        g.setColour(Ink(0xff424755));
        g.fillRect(track);
        g.setColour(Ink(0xffff4788));
        g.fillRect(thumb);
        return;
    }
    g.setColour(Ink(0x883b3058)); g.fillRoundedRectangle(track,2.5f);
    g.setGradientFill(juce::ColourGradient(Ink(0xffb15aff),thumb.getTopLeft(),
                                            Ink(0xff00e4ff),thumb.getBottomLeft(),false));
    g.fillRoundedRectangle(thumb,2.5f);
}

struct ScrollSkin final : juce::LookAndFeel_V4
{
    void drawScrollbar(G& g, juce::ScrollBar&, int x, int y, int w, int h,
                       bool vertical,int pos,int length,bool over,bool down) override
    {
        if (!vertical || length<=0) return;
        auto rail=Box(float(x),float(y),float(w),float(h));
        rail=rail.withSizeKeepingCentre(over||down?5.f:4.f,rail.getHeight());
        scrollbar(g,rail,rail.withY(float(pos)).withHeight(float(length)));
    }
};

inline void sidechain(G& g,float x,float y,bool on)
{
    const Box key(x-13.5f,y-12.5f,27.f,25.f);
    if constexpr (hardware::liteHardware)
    {
        g.setColour(Ink(on ? 0xff00cbff : 0xff424755));
        g.fillRect(key);
        g.setColour(Ink(on ? 0xff0a425f : 0xff252833));
        g.fillRect(key.reduced(1.f));
    }
    else
    {
        if (on) glow(g,x,y,23.f,Ink(0xac00dbff));
        g.setGradientFill(juce::ColourGradient(Ink(on?0xff0a425f:0xff382540),key.getTopLeft(),
                                               Ink(0xff0d1021),key.getBottomLeft(),false));
        g.fillRoundedRectangle(key,5.f);
        if (on)
        {
            g.setColour(Ink(0x4800dcff)); g.drawRoundedRectangle(key,5.f,4.2f);
        }
        g.setGradientFill(juce::ColourGradient(Ink(on?0xff87ffff:0xffb099ba),key.getTopLeft(),
                                               Ink(on?0xff00cbff:0xff675375),key.getBottomRight(),false));
        g.drawRoundedRectangle(key,5.f,on?1.55f:.8f);
    }
    g.setColour(Ink(on?0xffffffff:0xffcdc9da));
    g.setFont(juce::Font(juce::FontOptions(12.f)));
    g.drawText("SC",key,juce::Justification::centred);
}

inline void bubble(G& g,float x,float y,float r,float gain,bool active)
{
    if (r<1.f) return;
    const auto b=disc(x,y,r);
    const Ink hue(active?0xff00e8ff:0xffb9bfce);
    if constexpr (hardware::liteHardware)
    {
        g.setColour(Ink(0xff424755));
        g.fillEllipse(b);
        g.setColour(Ink(0xff252833));
        g.fillEllipse(b.reduced(1.f));
    }
    else
    {
        juce::ColourGradient sphere(Ink(0xff090a17),x,y,Ink(active?0xff562267:0xff595968),x+r,y,true);
        sphere.addColour(.67,Ink(active?0xff120d24:0xff181923));
        sphere.addColour(.90,Ink(active?0xff2b1641:0xff30313c));
        g.setGradientFill(sphere); g.fillEllipse(b);
        g.setGradientFill(juce::ColourGradient(Ink(active?0xffff99ff:0xff9a9da7),b.getTopLeft(),
                                               Ink(active?0xff9d66ff:0xff434753),b.getBottomRight(),false));
        g.drawEllipse(b,.87f);
        glow(g,x-r*.46f,y-r*.62f,r*.43f,Ink(active?0xe1ff86f5:0x56c8c9d0));
        glow(g,x+r*.34f,y+r*.75f,r*.34f,Ink(active?0xc6ff46ba:0x30babccc));
        g.setColour(Ink(active?0xfbffffff:0x74ffffff));
        g.fillEllipse(x-r*.59f,y-r*.73f,r*.25f,r*.115f);
    }
    // Centre every layer on the glass rim. Filled sectors keep the end
    // radial even when the gain is only a fraction above silence.
    const float angle = angleForGain(gain);
    const float halfWidth = juce::jmin(1.275f, r*.075f);
    if (angle>startAngle)
    {
        const auto band = [&](float half, Ink colour)
        {
            juce::Path arc;
            arc.addPieSegment(disc(x,y,r+half),startAngle,angle,(r-half)/(r+half));
            g.setColour(colour);
            g.fillPath(arc);
        };
        if (!hardware::liteHardware && active) band(halfWidth*2.15f,hue.withAlpha(.18f));
        band(halfWidth,hue);
        if constexpr (!hardware::liteHardware) band(halfWidth*.32f,Ink(active?0xffccffff:0xffd3d6df));
    }
    // Taper the index to the exact endpoint so its width cannot mask the arc.
    const Point centre(x,y);
    const auto tip = centre.getPointOnCircumference(r,angle);
    const auto base = centre.getPointOnCircumference(r*.61f,angle);
    const float width = halfWidth*1.22f;
    juce::Path pointer;
    pointer.addArrow({base,tip},width,width,halfWidth);
    g.setColour(Ink(active?0xffffffff:0xffe6e6e9));
    g.fillPath(pointer);
    if (!active)
    {
        g.setColour(Ink(0xffffc614));
        for (float k : {-.145f,.145f}) g.fillRoundedRectangle(x+r*(k-.065f),y-.31f*r,.13f*r,.62f*r,.6f);
    }
}

inline void pulse(G& g,float x,float y,float radius,float t,bool creating)
{
    if(t>=1.f || t<0.f) return;
    const float amount=creating?1.f-t:t,fade=std::sin(t*juce::MathConstants<float>::pi);
    if constexpr (hardware::liteHardware)
    {
        g.setColour(Ink(creating ? 0xff4feaff : 0xffff4788).withAlpha(fade));
        g.drawEllipse(disc(x, y, radius * (.82f + .3f * amount)), 1.f);
        return;
    }
    const int count=creating?7:11;
    if (!creating)
    {
        g.setColour(Ink(0xffc6eaff).withAlpha(.62f*(1.f-t)));
        g.drawEllipse(disc(x,y,radius*(.77f+t*.38f)),1.25f-t);
    }
    for(int n=0;n<count;++n)
    {
        const float a=juce::MathConstants<float>::twoPi*(float(n)/float(count)+.04f*t);
        const float d=radius*(.34f+amount*(.57f+.07f*(n%3)));
        const float px=x+std::sin(a)*d,py=y-std::cos(a)*d+(creating?0.f:2.f*t*t);
        const float r=(.95f+.49f*(n%3))*fade;
        g.setColour(Ink(n%2?0xff4feaff:0xffff76db).withAlpha(fade));g.drawEllipse(disc(px,py,r),.77f);
        g.setColour(juce::Colours::white.withAlpha(fade));g.fillEllipse(disc(px-r*.35f,py-r*.35f,r*.37f));
    }
}

struct State
{
    bool exists, active, sc, dragging, hover, selectedMaster;
    float level, phase;
    bool creating;
};

inline void row(G& g,Box b,const juce::String& name, int number,Ink colour,const State& s)
{
    const auto layout=columns(b.getWidth());
    const float cy=b.getCentreY(),x=b.getX(),kx=x+layout.knob,sx=x+layout.sc,dx=x+layout.erase;
    const float radius=juce::jmin(18.8f,b.getHeight()*.36f,layout.hitHalf*.86f);
    const float ringRadius=radius*.61f;
    const auto tint=colour.withAlpha(1.f).withMultipliedBrightness(1.38f);
    if constexpr (hardware::liteHardware)
    {
        auto face = b.reduced(1.f);
        g.setColour(tint);
        g.fillRect(face.removeFromLeft(3.f));
        g.setColour(Ink(s.selectedMaster ? 0xff412037 : s.hover ? 0xff2f3340 : 0xff1b1e27));
        g.fillRect(face);
    }
    else
    {
        g.setGradientFill(juce::ColourGradient(tint.withAlpha(s.selectedMaster?.3f:.15f),x,cy,
                           tint.withAlpha(0.f),x+juce::jmin(72.f,b.getWidth()),cy,false));
        g.fillRoundedRectangle(b.reduced(1.f,.65f),8.f);
        if (s.hover||s.selectedMaster)
        {
            g.setColour(Ink(s.selectedMaster?0x2fff72c0:0x0cffffff));
            g.fillRoundedRectangle(b.reduced(1.f,.65f),8.f);
        }
        g.setColour(Ink(0x359d91bc)); g.fillRect(x+8.f,b.getBottom()-.55f,b.getWidth()-10.f,.55f);
        juce::Path edge;
        edge.startNewSubPath(x+8.f,b.getY()+3.f);edge.lineTo(x+1.8f,cy-9.f);
        edge.lineTo(x+1.8f,cy+9.f);edge.lineTo(x+8.f,b.getBottom()-3.f);
        g.setColour(tint.withAlpha(.19f));g.strokePath(edge,juce::PathStrokeType(4.5f));
        g.setColour(tint);g.strokePath(edge,juce::PathStrokeType(1.44f));
    }
    float left=x+10.f;
    const float limit=sx-20.f;
    if (number>0 && layout.sc>101.f)
    {
        const float space=number<100?22.f:27.f;
        g.setFont(juce::Font(juce::FontOptions(14.f,juce::Font::bold)));g.setColour(tint);
        g.drawText(juce::String(number).paddedLeft('0',2),Box(left,b.getY(),space,b.getHeight()),juce::Justification::centredLeft);
        left+=space;
    }
    g.setColour(Ink(0xfffaf8ff));g.setFont(juce::Font(juce::FontOptions(b.getWidth()>252.f?15.6f:14.5f)));
    if(limit>left)g.drawFittedText(name,Box(left,b.getY(),limit-left,b.getHeight()).toNearestInt(),juce::Justification::centredLeft,1,.8f);
    if(layout.sc>14.f)sidechain(g,sx,cy,s.sc);
    const float t=juce::jlimit(0.f,1.f,s.phase);
    if (s.exists)
    {
        const float scale=t<1.f && s.creating
            ? 1.f-std::exp(-5.8f*t)*std::cos(10.f*t)*.73f : 1.f;
        bubble(g,kx,cy,radius*scale,s.level,s.active);
        if (s.dragging)
        {
            const auto db=s.level<=.00001f?juce::String::fromUTF8("-∞ dB"):juce::String(20.f*std::log10(s.level),1)+" dB";
            g.setColour(Ink(0xff98f7ff));g.setFont(juce::Font(juce::FontOptions(12.5f)));
            g.drawFittedText(db,Box(kx+radius+2.f,b.getY(),b.getRight()-kx-radius-2.f,b.getHeight()).toNearestInt(),
                             juce::Justification::centred,1,.75f);
        }
        else
        {
            const auto circle=disc(dx,cy,ringRadius);
            if constexpr (hardware::liteHardware) g.setColour(Ink(0xff252833));
            else g.setGradientFill(juce::ColourGradient(Ink(0xff422448),circle.getTopLeft(),Ink(0xff18102c),circle.getBottomRight(),false));
            g.fillEllipse(circle);g.setColour(Ink(0x9cbf86db)); g.drawEllipse(circle,.8f);
            g.setColour(Ink(0xfffaf7ff));const float d=ringRadius*.37f;
            g.drawLine(dx-d,cy-d,dx+d,cy+d,1.36f);g.drawLine(dx+d,cy-d,dx-d,cy+d,1.36f);
        }
    }
    else
    {
        g.setColour(Ink(0xffdec2ff).withAlpha(juce::jmin(1.f,2.f*t)));
        g.drawEllipse(disc(kx,cy,ringRadius),1.35f);
    }
    pulse(g,kx,cy,radius,t,s.creating);
}
} // namespace DAW::BubblegumGlass
