#pragma once
#include <juce_graphics/juce_graphics.h>
#include "../MixerScaleCore/FaderRangeCore.h"
#include "MixerHardwareRow.h"
#include "GraphicsQuality.h"
#include "VerticalMixerLayout.h"

namespace DAW::hardware
{
using Box = juce::Rectangle<float>;

inline void light(juce::Graphics& g, juce::Colour hue, juce::Line<float> line, float width)
{
    if (graphics::quality() != graphics::Quality::Low)
    {
        g.setColour(hue.withAlpha(.10f));
        g.drawLine(line, width * 2.45f);
        g.setColour(hue.withAlpha(.24f));
        g.drawLine(line, width * 1.55f);
    }
    g.setColour(hue);
    g.drawLine(line, width);
}
}

#include "MixerMetalFrame.h"
#include "MixerMetalControls.h"
#include "MixerEye.h"

namespace DAW::hardware
{
inline Box rect(mobile::PanelBounds b) { return Box(float(b.x),float(b.y),float(b.width),float(b.height)); }
inline Box keyFace(Box hit, bool horizontal)
{
    const float gap = juce::jlimit(.8f,3.5f,hit.getWidth()*.075f);
    return hit.reduced(gap,juce::jmin(hit.getHeight()*.14f, horizontal ? 4.f : 2.f));
}

inline Box eyeArea(int w, int crown)
{
    return {.26f*w, .31f*crown, .48f*w, .58f*crown};
}

inline Box valueArea(int w, const VerticalMixerLayout& l)
{
    return Box(0.f,float(l.laneTop-l.footer-2),float(w),float(l.footer))
        .withSizeKeepingCentre(juce::jlimit(48.f,132.f,.70f*w), juce::jmax(3.f, l.footer*.8f));
}

inline Box handle(Box lane, float position)
{
    const float width = juce::jmin(54.f, lane.getWidth()*.113f, lane.getHeight()*1.34f);
    return lane.withSizeKeepingCentre(width, width*.725f)
        .withCentre({lane.getX() + lane.getWidth()*position, lane.getCentreY()});
}

inline Box handle(const VerticalMixerLayout& l, float norm)
{
    return {l.railX-.5f*l.capWidth, l.yForLevel(norm)-.5f*l.capHeight,
            (float)l.capWidth, (float)l.capHeight};
}

// Gain and the latched overload are two states of the same glass display.
// The separate reset hit area may be taller, but never determines its paint.
inline void readout(juce::Graphics& g, Box b, float db, float clipOverDb, bool dragging)
{
    if (b.isEmpty() || !g.clipRegionIntersects(b.getSmallestIntegerContainer())) return;
    juce::Graphics::ScopedSaveState state(g);
    const bool clipped = clipOverDb > 0.f;
    const auto ink = juce::Colour(0xffff168d);
    const float radius = juce::jlimit(1.5f,7.f,b.getHeight()*.19f);
    if constexpr (liteHardware)
    {
        g.setColour(juce::Colour(clipped ? 0xffff5668 : dragging ? 0xffff4788 : 0xff424755));
        g.fillRect(b);
        b = b.reduced(.78f);
        g.setColour(juce::Colour(clipped ? 0xffaf1637 : 0xff0b0d13));
        g.fillRect(b);
    }
    else
    {
        auto bevel = juce::ColourGradient::vertical(juce::Colour(clipped ? 0xffffa3a7 : 0xff85858a),
                                                    juce::Colour(clipped ? 0xfff24b59 : 0xff47474a), b);
        bevel.addColour(.45,juce::Colour(clipped ? 0xffbd283b : 0xff303032));
        g.setGradientFill(bevel);
        g.fillRoundedRectangle(b,radius);
        b = b.reduced(.78f);
        auto glass = juce::ColourGradient::vertical(juce::Colour(clipped ? 0xffe21e3a : 0xff010102),
                                                    juce::Colour(clipped ? 0xff790518 : 0xff101012), b);
        glass.addColour(.65,juce::Colour(clipped ? 0xffa40823 : 0xff080809));
        g.setGradientFill(glass);
        g.fillRoundedRectangle(b,radius*.86f);
        if (graphics::quality() != graphics::Quality::Low)
        {
            const auto top = b.getTopLeft();
            auto gloss = juce::ColourGradient(juce::Colour(0x37ebfaff),top,juce::Colour(0x00ebfaff),
                                             top+juce::Point<float>(b.getWidth()*.18f,b.getHeight()*.5f),false);
            gloss.addColour(.78,juce::Colour(0x0aebfaff));
            g.setGradientFill(gloss);
            g.fillRoundedRectangle(b,radius*.86f);
        }
    }
    if (clipped)
    {
        const auto value = "CLIP +" + juce::String(clipOverDb, 1);
        const auto size = juce::jlimit(7.f,22.f,juce::jmin(b.getHeight()*.78f, b.getWidth()*.215f));
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(juce::FontOptions(size,juce::Font::bold)));
        g.drawFittedText(value,b.reduced(2.f,0.f).toNearestInt(),juce::Justification::centred,1,.62f);
        return;
    }
    if (dragging && !liteHardware)
    {
        g.setColour(ink);
        g.drawRoundedRectangle(b,radius*.86f,.85f);
    }
    const auto value = db <= -95.99f ? juce::String::fromUTF8("-\xe2\x88\x9e dB") :
                        juce::String(std::abs(db) < .05f ? 0.f : db, 1) + " dB";
    g.setColour(juce::Colour(0xffeff5f7));
    g.setFont(juce::Font(juce::FontOptions(juce::jlimit(8.f,24.f,juce::jmin(b.getHeight()*.82f, b.getWidth()*.259f)))));
    g.drawFittedText(value,b.reduced(1.f,0.f).toNearestInt(),juce::Justification::centred,1,.7f);
}

inline void rail(juce::Graphics& g, Box lane, Box cap, bool horizontal, bool dragging)
{
    if (cap.isEmpty() || !g.clipRegionIntersects(lane.expanded(30,3).getSmallestIntegerContainer())) return;
    juce::Graphics::ScopedSaveState state(g);
    const float across = horizontal ? cap.getHeight() : cap.getWidth();
    const auto pink = juce::Colour(liteHardware ? 0xffff4788 : 0xffff128a);
    const float thickness = horizontal ? juce::jlimit(1.5f,4.f,across*.16f)
                                       : juce::jlimit(1.45f,3.8f,across*.079f);
    const float radius = juce::jlimit(2.f,10.f,across*.29f);
    const auto trough = horizontal ? lane.withSizeKeepingCentre(lane.getWidth()+across*.68f,across*.82f)
                                   : lane;
    if constexpr (liteHardware)
    {
        g.setColour(juce::Colour(0xff0b0d13));
        g.fillRect(trough);
        const auto slot = horizontal ? lane.withSizeKeepingCentre(lane.getWidth(), thickness)
                                     : lane.withSizeKeepingCentre(thickness, lane.getHeight());
        g.setColour(juce::Colour(0xff424755));
        g.fillRect(slot);
        g.setColour(pink);
        g.fillRect(horizontal ? slot.withRight(cap.getCentreX()) : slot.withTop(cap.getCentreY()));
        fader(g, cap, horizontal, dragging);
        return;
    }
    if (flatAndroidFinish())
    {
        g.setColour(juce::Colour(0xff3a393e));
        g.fillRect(trough);
        g.setColour(juce::Colour(0xff0b0b0e));
        g.fillRect(trough.reduced(.8f));
    }
    else
    {
        auto edge = juce::ColourGradient::vertical(juce::Colour(0xff29292b),juce::Colour(0xff58575b),trough);
        edge.addColour(.25,juce::Colour(0xff111113));
        edge.addColour(.92,juce::Colour(0xff232324));
        g.setGradientFill(edge);
        g.fillRoundedRectangle(trough,radius);
        auto hollow = juce::ColourGradient::horizontal(juce::Colour(0xff060606),juce::Colour(0xff080809),trough);
        hollow.addColour(.22,juce::Colour(0xff151516));
        hollow.addColour(.54,juce::Colour(0xff09090a));
        hollow.addColour(.81,juce::Colour(0xff141416));
        if (horizontal) hollow = juce::ColourGradient::vertical(juce::Colour(0xff000000),juce::Colour(0xff18181a),trough);
        g.setGradientFill(hollow);
        g.fillRoundedRectangle(trough.reduced(.8f),radius*.85f);
    }
    const auto start = horizontal ? juce::Point<float>(lane.getX(),cap.getCentreY())
                                  : juce::Point<float>(cap.getCentreX(),lane.getBottom()-thickness);
    const auto end = horizontal ? juce::Point<float>(lane.getRight(),cap.getCentreY())
                                : juce::Point<float>(cap.getCentreX(),lane.getY()+thickness);
    g.setColour(juce::Colours::black);
    g.drawLine({start,end},thickness*1.6f);
    light(g,pink,{start,cap.getCentre()},thickness);
    g.setColour(pink);
    g.fillEllipse(start.x-thickness*.5f,start.y-thickness*.5f,thickness,thickness);
    fader(g,cap,horizontal,dragging);
}

// Number and name have separate typographic runs. Never squeeze the number
// into the name, even if the user enters an exceptionally long track title.
inline void title(juce::Graphics& g, Box area, const juce::String& name, int index,
                  juce::Colour accent, bool master, bool horizontal)
{
    if (area.isEmpty() || !g.clipRegionIntersects(area.getSmallestIntegerContainer())) return;
    juce::Graphics::ScopedSaveState state(g);
    const float h = area.getHeight(), w = area.getWidth();
    const float size = juce::jlimit(8.f, 24.f, juce::jmin(h*(horizontal ? .56f : .68f), w*.18f));
    if (horizontal && w > 58.f)
    {
        g.setColour(juce::Colour(0xff58585b));
        g.drawLine(area.getX(),area.getY()+h*.16f,area.getX(),area.getBottom()-h*.16f,.75f);
        area.removeFromLeft(w*.078f);
    }
    if (master && horizontal && h >= 22.f && w >= 64.f)
    {
        auto top = area.removeFromTop(.56f*h);
        g.setColour(juce::Colour(0xfffafafa));
        g.setFont(juce::Font(juce::FontOptions(size,juce::Font::bold)));
        g.drawFittedText("MASTER",top.toNearestInt(),juce::Justification::bottomLeft,1);
        g.setColour(juce::Colour(0xffbcbcc0));
        g.setFont(juce::Font(juce::FontOptions(size*.76f)));
        g.drawFittedText("Stereo Out",area.toNearestInt(),juce::Justification::topLeft,1);
        return;
    }
    if (!master && index > 0 && w >= 58.f)
    {
        const auto number = juce::String(index).paddedLeft('0',2);
        auto slot = area.removeFromLeft(juce::jmin(.33f*w,size*(index>99 ? 1.83f : 1.4f)));
        g.setColour(accent.withMultipliedBrightness(1.2f));
        g.setFont(juce::Font(juce::FontOptions(size,juce::Font::bold|juce::Font::italic)));
        g.drawFittedText(number,slot.toNearestInt(),juce::Justification::centredLeft,1,.62f);
        if (!horizontal)
        {
            g.setColour(juce::Colour(0xff8d8d92));
            g.drawLine(area.getX(),area.getY()+h*.22f,area.getX(),area.getBottom()-h*.22f,.7f);
        }
        area.removeFromLeft(size*.36f);
    }
    g.setColour(juce::Colour(0xfff6f6f9));
    g.setFont(juce::Font(juce::FontOptions(size,master ? juce::Font::bold : juce::Font::plain)));
    g.drawFittedText(master ? juce::String("MASTER") : name,area.toNearestInt(),
                     master && !horizontal ? juce::Justification::centred : juce::Justification::centredLeft,1,.79f);
}

inline void rowScale(juce::Graphics& g, const mobile::HardwareRow& row, const FaderRangeCore& range)
{
    const auto ticks = rect(row.meterTicks);
    const auto label = rect(row.panLabel);
    g.setColour(juce::Colour(0xffdddddf));
    if (!label.isEmpty())
    {
        g.setFont(juce::Font(juce::FontOptions(juce::jlimit(8.f,16.f,label.getHeight()*.94f))));
        g.drawText("PAN",label,juce::Justification::centred,false);
    }
    if (ticks.getHeight() < 1.f) return;
    const float mark = juce::jmin(3.f, ticks.getHeight() * .17f);
    const auto labels = ticks.withTrimmedTop(mark);
    const float font = juce::jlimit(7.5f,15.f, juce::jmin(ticks.getWidth()*.047f,labels.getHeight()*.94f));
    const juce::Font type {juce::FontOptions(font)};
    g.setFont(type);
    // Reserve space for the two colour boundaries before optional labels.
    // Draw a fine mark even when the text would overlap a neighbour.
    const int candidates[] = {0,-6,6,12,-12,-24,-48,-3,3};
    Box used[std::size(candidates)];
    int count = 0;
    for (int tick : candidates)
    {
        if (tick > range.getMaxDb()) continue;
        const float x = ticks.getX()+ticks.getWidth()*range.dbToNorm((float)tick);
        g.setColour(juce::Colour(tick == 0 ? 0xffff75ba : 0xffdddddf));
        g.drawLine(x,ticks.getY(),x,labels.getY(),tick == 0 ? 1.25f : .85f);
        if (ticks.getHeight() < 7.f) continue;
        const auto text = (tick > 0 ? juce::String("+") : juce::String())+juce::String(tick);
        const float w = juce::GlyphArrangement::getStringWidth(type,text) + 2.f;
        const auto box = labels.withSizeKeepingCentre(w,labels.getHeight()).withCentre({x,labels.getCentreY()});
        bool crowded = false;
        for (int i=0; i<count; ++i)
            if (used[i].intersects(box)) { crowded = true; break; }
        if (crowded) continue;
        g.drawText(text,box,juce::Justification::centred,false);
        used[count++] = box.expanded(1.f,0.f);
    }
}

inline void columnScale(juce::Graphics& g, const VerticalMixerLayout& l, const FaderRangeCore& range)
{
    if (l.travel() < 15) return;
    const float x = (float)(l.railX-l.capWidth/2-2);
    const auto width = x-l.scaleX;
    const float mark = juce::jlimit(1.4f,6.f,width*.20f);
    const float font = juce::jlimit(7.5f,14.f,width*.49f);
    const float unity = l.yForLevel(range.dbToNorm(0.f));
    float previous=-100.f;
    bool hasWarning = false, hasMaximum = false;
    for (const auto& tick : range.getDisplayTicks((float)l.travel()))
    {
        const auto y = l.yForLevel(range.dbToNorm(tick.db));
        const bool zero = std::abs(tick.db)<.05f;
        hasWarning = hasWarning || tick.db == -6.f;
        hasMaximum = hasMaximum || tick.db == range.getMaxDb();
        g.setColour(juce::Colour(zero ? 0xffff75ba : tick.isMajor ? 0xffd0cfd5 : 0xff76747a));
        g.drawLine(x-(tick.isMajor ? mark : .6f*mark),y,x,y,zero ? 1.24f : .78f);
        if (!tick.isMajor || width < 11.f || (!zero && (y-previous < font+.7f || std::abs(y-unity)<font+.7f))) continue;
        g.setFont(juce::Font(juce::FontOptions(font)));
        g.drawFittedText(tick.db < -95.f ? juce::String::fromUTF8("-\xe2\x88\x9e") : juce::String(tick.label),
            Box((float)l.scaleX,y-.55f*font,width-mark-.75f,1.1f*font).toNearestInt(),
            juce::Justification::centredRight,1,.68f);
        previous=y;
    }
    // Short channels may lack room to label -6 or the top stop. Preserve
    // their reference lines even when the adaptive tick list omits them.
    g.setColour(juce::Colour(0xffd0cfd5));
    const auto notch = [&](float y) { g.drawLine(x-mark,y,x,y,.78f); };
    if (!hasWarning) notch(l.yForLevel(range.dbToNorm(-6.f)));
    if (!hasMaximum) notch(l.yForLevel(1.f));
}
}
